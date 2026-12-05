/*
 * husky-gnss-bridge — AIDL android.hardware.gnss.IGnss -> NMEA -> pty (for gpsd)
 *
 * Talks to the Android container's AIDL GNSS HAL over /dev/binder using
 * libgbinder, forwards HAL NMEA sentences (synthesizes $GPRMC/$GPGGA from
 * GnssLocation callbacks if the HAL produces no NMEA) and writes them to a
 * pty that gpsd reads.
 *
 * Part of the L55-CMD/device-google-husky Ubuntu Touch port (defect #13).
 */

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <gbinder/gbinder.h>
#include <gbinder/gbinder_servicemanager.h>
#include <gbinder/gbinder_client.h>
#include <gbinder/gbinder_local_object.h>
#include <gbinder/gbinder_local_request.h>
#include <gbinder/gbinder_local_reply.h>
#include <gbinder/gbinder_remote_request.h>
#include <gbinder/gbinder_remote_reply.h>
#include <gbinder/gbinder_reader.h>
#include <gbinder/gbinder_writer.h>

/* ---- AIDL constants (android.hardware.gnss, Android 16) ---- */

#define IGnss_IFACE "android.hardware.gnss.IGnss"
#define IGnssCB_IFACE "android.hardware.gnss.IGnssCallback"
#define GNSS_SERVICE_NAME "android.hardware.gnss.IGnss/default"

enum {
    TX_setCallback = 1,
    TX_close = 2,
    TX_start = 14,
    TX_stop = 15,
    TX_setPositionMode = 20,
    TX_injectTime = 16,
    TX_injectLocation = 17,
    TX_startSvStatus = 23,
    TX_startNmea = 25,
    TX_stopNmea = 26,
};

enum {
    CB_setCapabilities = 1,
    CB_status = 2,
    CB_svStatus = 3,
    CB_location = 4,
    CB_nmea = 5,
    CB_acquireWakelock = 6,
    CB_releaseWakelock = 7,
    CB_setSystemInfo = 8,
    CB_requestTime = 9,
    CB_requestLocation = 10,
    CB_setSignalTypes = 11,
};

/* ---- state ---- */

static int g_pty_master = -1;
static GBinderServiceManager* g_sm;
static GBinderRemoteObject* g_remote;
static GBinderClient* g_client;
static GBinderLocalObject* g_cb_obj;
static volatile int g_running = 1;
static int g_nmea_count = 0;
static time_t g_start_time = 0;
static time_t g_last_nmea = 0;
static int g_synth_enabled = 0; /* becomes 1 if no HAL NMEA within SYNTH_DELAY_S */
#define SYNTH_DELAY_S 15
#define NMEA_WATCHDOG_S 30

static void logmsg(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "husky-gnss: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
}

/* ---- NMEA helpers ---- */

static void nmea_emit(const char* sentence)
{
    /* sentence without trailing CRLF; add checksum if caller left none */
    if (g_pty_master < 0)
        return;
    char buf[128];
    int n = snprintf(buf, sizeof(buf) - 2, "%s\r\n", sentence);
    if (n <= 0)
        return;
    ssize_t wr = write(g_pty_master, buf, (size_t)n);
    if (wr < 0 && errno != EAGAIN && errno != EWOULDBLOCK)
        logmsg("pty write failed: %s", strerror(errno));
}

static unsigned char nmea_cksum(const char* s)
{
    unsigned char c = 0;
    for (s++; *s && *s != '*'; s++)
        c ^= (unsigned char)*s;
    return c;
}

/* ---- GnssLocation fallback synthesis ---- */

typedef struct {
    int flags;
    double lat, lon, alt;
    float speed, bearing, hacc;
    int64_t time_ms;
    int valid;
} GnssLocationFields;

static void synth_from_location(const GnssLocationFields* f);

static void synth_from_location(const GnssLocationFields* f)
{
    char body[96];
    char out[128];
    struct tm tmv;
    time_t secs = (time_t)(f->time_ms / 1000);
    gmtime_r(&secs, &tmv);

    /* $GPRMC */
    char latdir = f->lat >= 0 ? 'N' : 'S';
    char londir = f->lon >= 0 ? 'E' : 'W';
    double alat = fabs(f->lat), alon = fabs(f->lon);
    double mlat = (alat - floor(alat)) * 60.0;
    double mlon = (alon - floor(alon)) * 60.0;
    snprintf(body, sizeof(body),
        "GPRMC,%02d%02d%02d.00,A,%02d%07.4f,%c,%03d%07.4f,%c,%.1f,%.1f,%02d%02d%02d,,",
        tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
        (int)floor(alat), mlat, latdir,
        (int)floor(alon), mlon, londir,
        (double)f->speed * 1.943844, /* m/s -> knots */
        (double)f->bearing,
        tmv.tm_mday, tmv.tm_mon + 1, tmv.tm_year % 100);
    snprintf(out, sizeof(out), "$%s*%02X", body, nmea_cksum(body));
    nmea_emit(out);

    /* $GPGGA */
    snprintf(body, sizeof(body),
        "GPGGA,%02d%02d%02d.00,%02d%07.4f,%c,%03d%07.4f,%c,1,08,0.9,%.1f,M,,M,,",
        tmv.tm_hour, tmv.tm_min, tmv.tm_sec,
        (int)floor(alat), mlat, latdir,
        (int)floor(alon), mlon, londir,
        f->alt);
    snprintf(out, sizeof(out), "$%s*%02X", body, nmea_cksum(body));
    nmea_emit(out);
}


/* Skip the interface token gbinder leaves at the head of the request:
 * int32 strict-policy, int32 worksource, int32 token magic, String16 iface */
static void skip_token(GBinderReader* reader)
{
    gint32 dummy;
    gbinder_reader_read_int32(reader, &dummy);
    gbinder_reader_read_int32(reader, &dummy);
    gbinder_reader_read_int32(reader, &dummy);
    gbinder_reader_skip_string16(reader);
}

/* ---- IGnssCallback handler ---- */

static GBinderLocalReply* gnss_cb_handler(
    GBinderLocalObject* obj,
    GBinderRemoteRequest* req,
    guint code,
    guint flags,
    int* status,
    void* user_data)
{
    (void)user_data;
    GBinderReader reader;
    logmsg("cb code=%u flags=%x", code, flags);

    switch (code) {
    case CB_nmea: {
        gbinder_remote_request_init_reader(req, &reader);
        {
            /* Parse the raw parcel ourselves; gbinder's string helpers
             * reject these parcels. Layout (verified by hexdump):
             *   int32 strict-policy, int32 worksource, int32 token-magic,
             *   int32 iface-charcount, UTF-16 iface + NUL, pad4,
             *   int64 timestamp (8-aligned),
             *   int32 nmea-charcount, UTF-16LE NMEA + NUL, pad4. */
            gsize sz = 0;
            const unsigned char* d = gbinder_reader_get_data(&reader, &sz);
            if (d && sz > 16) {
                guint32 ilen;
                memcpy(&ilen, d + 12, 4);
                gsize off = 16 + ((gsize)ilen + 1) * 2;
                off = (off + 3) & ~(gsize)3;      /* pad4 */
                off = (off + 7) & ~(gsize)7;      /* int64 align */
                off += 8;                          /* timestamp */
                if (off + 4 <= sz) {
                    gint32 slen;
                    memcpy(&slen, d + off, 4);
                    off += 4;
                    if (slen > 0 && slen < 1000 && off + (gsize)slen * 2 <= sz) {
                        char buf[1024];
                        for (gint32 i = 0; i < slen; i++) {
                            guint16 ch;
                            memcpy(&ch, d + off + (gsize)i * 2, 2);
                            buf[i] = (ch > 0 && ch < 0x80) ? (char)ch : ' ';
                        }
                        size_t l = slen;
                        buf[l] = 0;
                        while (l > 0 && (buf[l-1] == '\n' || buf[l-1] == '\r' || buf[l-1] == ' '))
                            buf[--l] = 0;
                        if (l > 0) {
                            g_nmea_count++;
                            g_last_nmea = time(NULL);
                            static int flog = 0;
                            if (flog < 5) {
                                flog++;
                                logmsg("nmea out: %s", buf);
                            }
                            nmea_emit(buf);
                        }
                    }
                }
            }
        }
        break;
    }
    case CB_location: {
        GnssLocationFields f;
        memset(&f, 0, sizeof(f));
        gbinder_remote_request_init_reader(req, &reader);
        {
            gint32 present = 0, size = 0;
            skip_token(&reader);
            gbinder_reader_read_int32(&reader, &present); /* non-null marker */
            gbinder_reader_read_int32(&reader, &size);    /* parcelable size */
            double dtmp;
            float ftmp;
            gbinder_reader_read_int32(&reader, &f.flags);
            gbinder_reader_read_double(&reader, &f.lat);
            gbinder_reader_read_double(&reader, &f.lon);
            gbinder_reader_read_double(&reader, &f.alt);
            gbinder_reader_read_double(&reader, &dtmp); f.speed = (float)dtmp;
            gbinder_reader_read_double(&reader, &dtmp); f.bearing = (float)dtmp;
            gbinder_reader_read_double(&reader, &dtmp); f.hacc = (float)dtmp;
            gbinder_reader_read_double(&reader, &dtmp); /* vAcc */
            gbinder_reader_read_double(&reader, &dtmp); /* sAcc */
            gbinder_reader_read_double(&reader, &dtmp); /* bAcc */
            (void)ftmp;
            gint64 tms = 0;
            gbinder_reader_read_int64(&reader, &tms);
            f.time_ms = tms;
            f.valid = 1;
        }
        if (f.valid) {
            logmsg("location: %.6f %.6f alt=%.1f acc=%.1f",
                f.lat, f.lon, f.alt, (double)f.hacc);
            if (g_synth_enabled)
                synth_from_location(&f);
        }
        break;
    }
    case CB_status: {
        guint32 st = 99;
        gbinder_remote_request_init_reader(req, &reader);
        skip_token(&reader);
        gbinder_reader_read_uint32(&reader, &st);
        logmsg("gnss status: %u", st);
        break;
    }
    case CB_svStatus: {
        gint32 n = 0;
        gbinder_remote_request_init_reader(req, &reader);
        skip_token(&reader);
        gbinder_reader_read_int32(&reader, &n);
        logmsg("sv status: %d satellites", n);
        break;
    }
    case CB_setCapabilities:
        logmsg("capabilities callback");
        break;
    case CB_setSystemInfo:
        logmsg("system info callback");
        break;
    default:
        break;
    }

    if (flags & GBINDER_TX_FLAG_ONEWAY)
        return NULL;

    GBinderLocalReply* reply = gbinder_local_object_new_reply(obj);
    if (reply) {
        gbinder_local_reply_append_int32(reply, 0);
    }
    if (status)
        *status = 0;
    return reply;
}

/* ---- IGnss client calls ---- */

static int gnss_call0(guint32 code, const char* name)
{
    GBinderLocalRequest* req = gbinder_client_new_request(g_client);
    int status = -1;
    GBinderRemoteReply* reply =
        gbinder_client_transact_sync_reply(g_client, code, req, &status);
    int ret = -1;
    if (reply) {
        GBinderReader reader;
        gbinder_remote_reply_init_reader(reply, &reader);
        {
            gint32 exc = -1;
            gbinder_reader_read_int32(&reader, &exc);
            ret = (exc == 0) ? 0 : -1;
        }
        gbinder_remote_reply_unref(reply);
    }
    logmsg("%s: %s (status=%d)", name, ret == 0 ? "ok" : "FAILED", status);
    gbinder_local_request_unref(req);
    return ret;
}

static int gnss_set_callback(void)
{
    GBinderLocalRequest* req = gbinder_client_new_request(g_client);
    gbinder_local_request_append_local_object(req, g_cb_obj);
    int status = -1;
    GBinderRemoteReply* reply =
        gbinder_client_transact_sync_reply(g_client, TX_setCallback, req, &status);
    int ret = -1;
    if (reply) {
        GBinderReader reader;
        gbinder_remote_reply_init_reader(reply, &reader);
        {
            gint32 exc = -1;
            gbinder_reader_read_int32(&reader, &exc);
            ret = (exc == 0) ? 0 : -1;
        }
        gbinder_remote_reply_unref(reply);
    }
    logmsg("setCallback: %s (status=%d)", ret == 0 ? "ok" : "FAILED", status);
    gbinder_local_request_unref(req);
    return ret;
}

static int gnss_set_position_mode(void)
{
    GBinderLocalRequest* req = gbinder_client_new_request(g_client);
    /* PositionModeOptions parcelable: non-null marker, header(size), 6 x int32 */
    gbinder_local_request_append_int32(req, 1);  /* non-null parcelable */
    gbinder_local_request_append_int32(req, 24); /* content size */
    gbinder_local_request_append_int32(req, 0);  /* mode = STANDALONE */
    gbinder_local_request_append_int32(req, 0);  /* recurrency = PERIODIC */
    gbinder_local_request_append_int32(req, 1000); /* minIntervalMs */
    gbinder_local_request_append_int32(req, 0);  /* preferredAccuracyMeters */
    gbinder_local_request_append_int32(req, 0);  /* preferredTimeMs */
    gbinder_local_request_append_int32(req, 0);  /* lowPowerMode = false */
    int status = -1;
    GBinderRemoteReply* reply =
        gbinder_client_transact_sync_reply(g_client, TX_setPositionMode, req, &status);
    int ret = -1;
    if (reply) {
        GBinderReader reader;
        gbinder_remote_reply_init_reader(reply, &reader);
        {
            gint32 exc = -1;
            gbinder_reader_read_int32(&reader, &exc);
            ret = (exc == 0) ? 0 : -1;
        }
        gbinder_remote_reply_unref(reply);
    }
    logmsg("setPositionMode: %s (status=%d)", ret == 0 ? "ok" : "FAILED", status);
    gbinder_local_request_unref(req);
    return ret;
}

/* ---- coarse location injection (-i lat lon) ---- */

static int gnss_inject_location(double lat, double lon)
{
    /* GnssLocation parcelable, hand-packed (content offsets):
     *   0  int32 flags (HAS_LAT_LONG|HAS_HORIZONTAL_ACCURACY = 0x11)
     *   4  pad
     *   8  9 x double (lat, lon, alt, speed, bearing, hacc, vacc, sacc, bacc)
     *   80 int64 timestampMillis
     *   88 nested ElapsedRealtime parcelable: marker, size=24,
     *      int32 0, pad, int64 0, double 0  (32 bytes total)
     * total content = 120 bytes */
    /* variant selected by env HGB_VARIANT: 1 = nested marker+size (120B),
     * 2 = nested size-only (112B) */
    int variant = getenv("HGB_VARIANT") ? atoi(getenv("HGB_VARIANT")) : 1;
    unsigned char c[120];
    memset(c, 0, sizeof(c));
    guint32 flags = 0x11;
    memcpy(c + 0, &flags, 4);
    double vals[9] = { lat, lon, 0, 0, 0, 2000.0, 0, 0, 0 };
    memcpy(c + 8, vals, sizeof(vals));
    gint64 tms = (gint64)time(NULL) * 1000;
    memcpy(c + 80, &tms, 8);
    int clen;
    if (variant == 2) {
        guint32 nsize = 24;
        memcpy(c + 88, &nsize, 4);      /* size only */
        /* nested content at 92: int32 flags, int64 @8-align, double */
        clen = 92 + 4 + 4 + 8 + 8;      /* with padding: 116 -> align check */
        clen = 116;
    } else {
        guint32 one = 1, nsize = 24;
        memcpy(c + 88, &one, 4);
        memcpy(c + 92, &nsize, 4);
        clen = 120;
    }

    GBinderLocalRequest* req = gbinder_client_new_request(g_client);
    gbinder_local_request_append_int32(req, 1);   /* non-null marker */
    gbinder_local_request_append_int32(req, clen); /* content size */
    for (int i = 0; i < clen; i += 4) {
        guint32 w;
        memcpy(&w, c + i, 4);
        gbinder_local_request_append_int32(req, w);
    }
    int status = -1;
    GBinderRemoteReply* reply =
        gbinder_client_transact_sync_reply(g_client, TX_injectLocation, req, &status);
    int ret = -1;
    if (reply) {
        GBinderReader r;
        gbinder_remote_reply_init_reader(reply, &r);
        gint32 exc = -1;
        gbinder_reader_read_int32(&r, &exc);
        ret = (exc == 0) ? 0 : -1;
        gbinder_remote_reply_unref(reply);
    }
    logmsg("injectLocation(%.4f, %.4f): %s (status=%d)",
        lat, lon, ret == 0 ? "ok" : "FAILED", status);
    gbinder_local_request_unref(req);
    return ret;
}

/* ---- pty ---- */

static int pty_open(void)
{
    int m = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (m < 0) {
        logmsg("posix_openpt: %s", strerror(errno));
        return -1;
    }
    if (grantpt(m) || unlockpt(m)) {
        logmsg("grantpt/unlockpt: %s", strerror(errno));
        close(m);
        return -1;
    }
    const char* slave = ptsname(m);
    if (!slave) {
        logmsg("ptsname failed");
        close(m);
        return -1;
    }
    logmsg("pty slave: %s", slave);
    /* stable symlink for gpsd config */
    unlink("/run/husky-gnss-pty");
    if (symlink(slave, "/run/husky-gnss-pty") == 0)
        logmsg("symlink: /run/husky-gnss-pty -> %s", slave);
    return m;
}

/* ---- main ---- */

static void on_signal(int sig)
{
    (void)sig;
    g_running = 0;
}

static gboolean on_tick(gpointer user_data)
{
    if (!g_synth_enabled && g_nmea_count == 0 &&
        time(NULL) - g_start_time > SYNTH_DELAY_S) {
        g_synth_enabled = 1;
        logmsg("no HAL NMEA after %ds; synthesizing from GnssLocation",
            SYNTH_DELAY_S);
    }
    /* NMEA watchdog: the HAL sometimes silently drops the NMEA stream
     * (observed after system suspend); re-kick the session on silence. */
    if (g_start_time) {
        static time_t last_rekick = 0;
        time_t ref = g_last_nmea > g_start_time ? g_last_nmea : g_start_time;
        if (last_rekick > ref)
            ref = last_rekick;
        if (time(NULL) - ref > NMEA_WATCHDOG_S) {
            last_rekick = time(NULL);
            logmsg("NMEA silent for %ds; re-kicking GNSS session",
                NMEA_WATCHDOG_S);
            gnss_call0(TX_stop, "watchdog stop");
            gnss_call0(TX_stopNmea, "watchdog stopNmea");
            gnss_call0(TX_startNmea, "watchdog startNmea");
            gnss_call0(TX_start, "watchdog start");
        }
    }
    if (!g_running) {
        g_main_loop_quit((GMainLoop*)user_data);
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

int main(int argc, char** argv)
{
    (void)argc;
    (void)argv;

    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    int inject_mode = (argc > 3 && strcmp(argv[1], "-i") == 0);
    double inj_lat = 0, inj_lon = 0;
    if (inject_mode) {
        inj_lat = g_ascii_strtod(argv[2], NULL);
        inj_lon = g_ascii_strtod(argv[3], NULL);
    } else {
        g_pty_master = pty_open();
        if (g_pty_master < 0)
            return 1;
    }

    /* AIDL servicemanager on the shared binder node; pick the protocol
     * dialect that actually returns a non-empty service list (the aidlN
     * versions differ in parcel format; wrong dialect lists nothing). */
    static const char* protos[] = { "aidl6", "aidl5", "aidl4", "aidl3", "aidl2", "aidl", NULL };
    const char* chosen = NULL;
    if (argc > 1 && protos[0] && argv[1][0] != '-') { /* explicit protocol override */
        protos[0] = argv[1];
        protos[1] = NULL;
    }
    for (int i = 0; protos[i] && !g_sm; i++) {
        GBinderServiceManager* sm = gbinder_servicemanager_new2("/dev/binder", protos[i], NULL);
        if (!sm || !gbinder_servicemanager_is_present(sm)) {
            if (sm)
                gbinder_servicemanager_unref(sm);
            continue;
        }
        char** list = gbinder_servicemanager_list_sync(sm);
        int n = 0;
        for (char** p = list; p && *p; p++)
            n++;
        logmsg("protocol %s: %d services", protos[i], n);
        if (n > 0) {
            g_sm = sm;
            chosen = protos[i];
            if (argc > 1 && strcmp(argv[1], "-l") == 0) {
                for (char** p = list; p && *p; p++)
                    fprintf(stderr, "svc: %s\n", *p);
            }
        }
        g_strfreev(list);
        if (!g_sm)
            gbinder_servicemanager_unref(sm);
    }
    if (argc > 1 && strcmp(argv[1], "-l") == 0)
        return g_sm ? 0 : 1;
    if (!g_sm) {
        logmsg("no usable AIDL servicemanager on /dev/binder");
        return 1;
    }
    logmsg("servicemanager up (protocol %s)", chosen);

    int sm_status = -1;
    g_remote = gbinder_servicemanager_get_service_sync(
        g_sm, GNSS_SERVICE_NAME, &sm_status);
    if (!g_remote) {
        logmsg("cannot get %s (status=%d)", GNSS_SERVICE_NAME, sm_status);
        return 1;
    }
    logmsg("got %s", GNSS_SERVICE_NAME);

    g_client = gbinder_client_new(g_remote, IGnss_IFACE);
    if (!g_client) {
        logmsg("client setup failed");
        return 1;
    }
    if (inject_mode)
        return gnss_inject_location(inj_lat, inj_lon) == 0 ? 0 : 1;

    g_cb_obj = gbinder_servicemanager_new_local_object(
        g_sm, IGnssCB_IFACE, gnss_cb_handler, NULL);
    if (g_cb_obj)
        gbinder_local_object_set_stability(g_cb_obj, GBINDER_STABILITY_VINTF);
    if (!g_cb_obj) {
        logmsg("callback setup failed");
        return 1;
    }

    if (gnss_set_callback() != 0)
        return 1;
    if (gnss_set_position_mode() != 0)
        logmsg("continuing despite setPositionMode failure");
    gnss_call0(TX_startNmea, "startNmea");

    /* inject current UTC time to speed cold start;
     * timeReferenceMs must be elapsedRealtime (monotonic since boot) */
    {
        struct timespec ts, tb;
        clock_gettime(CLOCK_REALTIME, &ts);
        clock_gettime(CLOCK_BOOTTIME, &tb);
        GBinderLocalRequest* req = gbinder_client_new_request(g_client);
        gbinder_local_request_append_int64(req, (gint64)ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
        gbinder_local_request_append_int64(req, (gint64)tb.tv_sec * 1000 + tb.tv_nsec / 1000000);
        gbinder_local_request_append_int32(req, 500); /* uncertainty ms */
        int st = -1;
        GBinderRemoteReply* rep =
            gbinder_client_transact_sync_reply(g_client, TX_injectTime, req, &st);
        logmsg("injectTime: %s", rep ? "sent" : "failed");
        if (rep)
            gbinder_remote_reply_unref(rep);
        gbinder_local_request_unref(req);
    }

    if (gnss_call0(TX_startSvStatus, "startSvStatus") != 0)
        logmsg("continuing without SV status stream");
    if (gnss_call0(TX_start, "start") != 0)
        return 1;

    g_start_time = time(NULL);
    logmsg("GNSS started; forwarding NMEA to %s", "/run/husky-gnss-pty");

    GMainLoop* loop = g_main_loop_new(NULL, FALSE);
    g_timeout_add_seconds(1, on_tick, loop);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);

    logmsg("shutting down");
    gnss_call0(TX_stop, "stop");
    gnss_call0(TX_stopNmea, "stopNmea");
    gnss_call0(TX_close, "close");
    return 0;
}
