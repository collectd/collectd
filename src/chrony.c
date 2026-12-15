/* chrony plugin for collectd (monitoring of chrony time server daemon)
 **********************************************************************
 * Copyright (C) Claudius M Zingerli, ZSeng, 2015-2016
 *
 * Internals roughly based on the ntpd plugin
 * Some functions copied from chronyd/web (as marked)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of version 2 of the GNU General Public License as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 *
 * TODO:
 *	- More robust udp parsing (using offsets instead of structs?)
 *	  -> Currently chrony parses its data the same way as we do (using
 *structs)
 *	- Plausibility checks on values received
 *	  -> Done at higher levels
 */

#include "collectd.h"

#include "plugin.h"              /* plugin_register_*, plugin_dispatch_values */
#include "utils/common/common.h" /* auxiliary functions */
#include "utils_complain.h"

#if HAVE_NETDB_H
#include <netdb.h> /* struct addrinfo */
#endif
#if HAVE_ARPA_INET_H
#include <arpa/inet.h> /* ntohs/ntohl */
#endif

#include <sys/stat.h> /* chmod */
#include <sys/un.h>   /* struct sockaddr_un */

/* AIX doesn't have MSG_DONTWAIT */
#ifndef MSG_DONTWAIT
#define MSG_DONTWAIT MSG_NONBLOCK
#endif

#define CONFIG_KEY_HOST "Host"
#define CONFIG_KEY_PORT "Port"
#define CONFIG_KEY_TIMEOUT "Timeout"
#define CONFIG_KEY_SOCKET "Socket"
#define CONFIG_KEY_SERVER_STATS "ServerStats"
#define CONFIG_KEY_CLIENTS "Clients"
#define CONFIG_KEY_CLIENTS_INTERVAL "ClientsInterval"
#define CONFIG_KEY_NTP_DATA "NTPData"
#define CONFIG_KEY_AUTH_DATA "AuthData"

#define URAND_DEVICE_PATH                                                      \
  "/dev/urandom" /* Used to initialize seq nr generator */
#define RAND_DEVICE_PATH                                                       \
  "/dev/random" /* Used to initialize seq nr generator (fall back) */

static const char *g_config_keys[] = {CONFIG_KEY_HOST,
                                      CONFIG_KEY_PORT,
                                      CONFIG_KEY_TIMEOUT,
                                      CONFIG_KEY_SOCKET,
                                      CONFIG_KEY_SERVER_STATS,
                                      CONFIG_KEY_CLIENTS,
                                      CONFIG_KEY_CLIENTS_INTERVAL,
                                      CONFIG_KEY_NTP_DATA,
                                      CONFIG_KEY_AUTH_DATA};

static int g_config_keys_num = STATIC_ARRAY_SIZE(g_config_keys);
static int g_chrony_is_connected;
static int g_chrony_socket = -1;
static time_t g_chrony_timeout = -1;
static char *g_chrony_plugin_instance;
static char *g_chrony_host;
static char *g_chrony_port;
/* Path of the unix command socket of chronyd. When set, the plugin uses this
 * socket instead of UDP. */
static char *g_chrony_socket_path;
/* Path of the local socket that chronyd sends its replies to. */
static char g_chrony_local_path[sizeof(((struct sockaddr_un *)0)->sun_path)];
static uint32_t g_chrony_rand = 1;
static uint32_t g_chrony_seq_is_initialized;
static bool g_chrony_server_stats;
static bool g_chrony_clients;
static bool g_chrony_ntp_data;
static bool g_chrony_auth_data;
/* Minimum time between two reads of the client log. Zero means every read. */
static cdtime_t g_chrony_clients_interval;
static cdtime_t g_chrony_clients_last;
static c_complain_t g_chrony_server_stats_complaint = C_COMPLAIN_INIT_STATIC;
static c_complain_t g_chrony_clients_complaint = C_COMPLAIN_INIT_STATIC;
static c_complain_t g_chrony_ntp_data_complaint = C_COMPLAIN_INIT_STATIC;
static c_complain_t g_chrony_auth_data_complaint = C_COMPLAIN_INIT_STATIC;

#define PLUGIN_NAME_SHORT "chrony"
#define PLUGIN_NAME PLUGIN_NAME_SHORT " plugin"
#define DAEMON_NAME PLUGIN_NAME_SHORT
#define CHRONY_DEFAULT_HOST "localhost"
#define CHRONY_DEFAULT_PORT "323"
#define CHRONY_DEFAULT_TIMEOUT 2

/* Return codes (collectd expects non-zero on errors) */
#define CHRONY_RC_OK 0
#define CHRONY_RC_FAIL 1

/* Chronyd command packet variables adapted from chrony/candm.h (GPL2) */
#define PROTO_VERSION_NUMBER 6
#define IPADDR_UNSPEC 0
#define IPADDR_INET4 1
#define IPADDR_INET6 2
#define IPV6_STR_MAX_SIZE (8 * 4 + 7 + 1)
#define MODE_REFCLOCK 2

typedef enum { PKT_TYPE_CMD_REQUEST = 1, PKT_TYPE_CMD_REPLY = 2 } ePacketType;

typedef enum {
  REQ_N_SOURCES = 14,
  REQ_SOURCE_DATA = 15,
  REQ_TRACKING = 33,
  REQ_SOURCE_STATS = 34,
  REQ_SERVER_STATS = 54,
  REQ_NTP_DATA = 57,
  REQ_AUTH_DATA = 67,
  REQ_CLIENT_ACCESSES_BY_INDEX3 = 68,
} eDaemonRequests;

typedef enum {
  RPY_NULL = 1,
  RPY_N_SOURCES = 2,
  RPY_SOURCE_DATA = 3,
  RPY_MANUAL_TIMESTAMP = 4,
  RPY_TRACKING = 5,
  RPY_SOURCE_STATS = 6,
  RPY_RTC = 7,
  RPY_SERVER_STATS = 14,
  RPY_NTP_DATA = 16,
  RPY_AUTH_DATA = 20,
  RPY_CLIENT_ACCESSES_BY_INDEX3 = 21,
  RPY_SERVER_STATS2 = 22,
  RPY_SERVER_STATS3 = 24,
  RPY_SERVER_STATS4 = 25,
  RPY_NTP_DATA2 = 26,
} eDaemonReplies;

/* Sizes of the request and reply headers (chrony/candm.h). */
#define CHRONY_REQUEST_HEADER_SIZE 20
#define CHRONY_REPLY_HEADER_SIZE 28
/* chronyd does not send a reply that is longer than the request (protection
 * against traffic amplification). The longest reply that the plugin requests
 * with chrony_query_raw() is the client log reply with 520 bytes. chronyd
 * accepts requests up to sizeof(CMD_Request), which is more than 520 bytes. */
#define CHRONY_REQUEST_SIZE 520
#define CHRONY_MAX_REPLY_DATA (CHRONY_REQUEST_SIZE - CHRONY_REPLY_HEADER_SIZE)

/* Client log (RPY_ClientAccessesByIndex in chrony/candm.h). */
#define CHRONY_MAX_CLIENT_ACCESSES 8
#define CHRONY_CLIENTS_HEADER_SIZE 12
#define CHRONY_CLIENT_SIZE 60
#define CHRONY_NTP_INTERVAL_NONE 127
#define CHRONY_LAST_HIT_NEVER UINT32_MAX

#if defined(__GNUC__) || defined(__SUNPRO_C) || defined(lint)
#/* extension to enforce struct packing. */
#define ATTRIB_PACKED __attribute__((packed))
#else
#error Not defining packed attribute (unknown compiler)
#define ATTRIB_PACKED
#endif

typedef struct ATTRIB_PACKED {
  int32_t value;
} tFloat;

typedef struct ATTRIB_PACKED {
  uint32_t tv_sec_high;
  uint32_t tv_sec_low;
  uint32_t tv_nsec;
} tTimeval;

typedef enum {
  STT_SUCCESS = 0,
  STT_FAILED = 1,
  STT_UNAUTH = 2,
  STT_INVALID = 3,
  STT_NOSUCHSOURCE = 4,
  STT_INVALIDTS = 5,
  STT_NOTENABLED = 6,
  STT_BADSUBNET = 7,
  STT_ACCESSALLOWED = 8,
  STT_ACCESSDENIED = 9,
  STT_NOHOSTACCESS = 10,
  STT_SOURCEALREADYKNOWN = 11,
  STT_TOOMANYSOURCES = 12,
  STT_NORTC = 13,
  STT_BADRTCFILE = 14,
  STT_INACTIVE = 15,
  STT_BADSAMPLE = 16,
  STT_INVALIDAF = 17,
  STT_BADPKTVERSION = 18,
  STT_BADPKTLENGTH = 19
} eChrony_Status;

/* Chrony client request packets */
typedef struct ATTRIB_PACKED {
  uint8_t f_dummy0[80]; /* Chrony expects 80bytes dummy data (Avoiding UDP
                           Amplification) */
} tChrony_Req_Tracking;

typedef struct ATTRIB_PACKED {
  uint32_t f_n_sources;
} tChrony_Req_N_Sources;

typedef struct ATTRIB_PACKED {
  int32_t f_index;
  uint8_t f_dummy0[44];
} tChrony_Req_Source_data;

typedef struct ATTRIB_PACKED {
  int32_t f_index;
  uint8_t f_dummy0[56];
} tChrony_Req_Source_stats;

typedef struct ATTRIB_PACKED {
  struct {
    uint8_t f_version;
    uint8_t f_type;
    uint8_t f_dummy0;
    uint8_t f_dummy1;
    uint16_t f_cmd;
    uint16_t f_cmd_try;
    uint32_t f_seq;

    uint32_t f_dummy2;
    uint32_t f_dummy3;
  } header; /* Packed: 20Bytes */
  union {
    tChrony_Req_N_Sources n_sources;
    tChrony_Req_Source_data source_data;
    tChrony_Req_Source_stats source_stats;
    tChrony_Req_Tracking tracking;
  } body;
  uint8_t padding[4 + 16]; /* Padding to match minimal response size */
} tChrony_Request;

/* Chrony daemon response packets */
typedef struct ATTRIB_PACKED {
  uint32_t f_n_sources;
} tChrony_Resp_N_Sources;

typedef struct ATTRIB_PACKED {
  union {
    uint32_t ip4;
    uint8_t ip6[16];
  } addr;
  uint16_t f_family;
  uint16_t padding;
} tChrony_IPAddr;

typedef struct ATTRIB_PACKED {
  tChrony_IPAddr addr;
  int16_t f_poll;     /* 2^f_poll = Time between polls (s) */
  uint16_t f_stratum; /* Remote clock stratum */
  uint16_t f_state;   /* 0 = RPY_SD_ST_SYNC,    1 = RPY_SD_ST_UNREACH,   2 =
                         RPY_SD_ST_FALSETICKER */
  /* 3 = RPY_SD_ST_JITTERY, 4 = RPY_SD_ST_CANDIDATE, 5 = RPY_SD_ST_OUTLIER */
  uint16_t f_mode;  /* 0 = RPY_SD_MD_CLIENT,  1 = RPY_SD_MD_PEER,      2 =
                       RPY_SD_MD_REF         */
  uint16_t f_flags; /* unused */
  uint16_t
      f_reachability; /* Bit mask of successfull tries to reach the source */

  uint32_t f_since_sample;     /* Time since last sample (s) */
  tFloat f_origin_latest_meas; /*  */
  tFloat f_latest_meas;        /*  */
  tFloat f_latest_meas_err;    /*  */
} tChrony_Resp_Source_data;

typedef struct ATTRIB_PACKED {
  uint32_t f_ref_id;
  tChrony_IPAddr addr;
  uint32_t f_n_samples;       /* Number of measurements done   */
  uint32_t f_n_runs;          /* How many measurements to come */
  uint32_t f_span_seconds;    /* For how long we're measuring  */
  tFloat f_rtc_seconds_fast;  /* ??? */
  tFloat f_rtc_gain_rate_ppm; /* Estimated relative frequency error */
  tFloat f_skew_ppm;       /* Clock skew (ppm) (worst case freq est error (skew:
                              peak2peak)) */
  tFloat f_est_offset;     /* Estimated offset of source */
  tFloat f_est_offset_err; /* Error of estimation        */
} tChrony_Resp_Source_stats;

typedef struct ATTRIB_PACKED {
  uint32_t f_ref_id;
  tChrony_IPAddr addr;
  uint16_t f_stratum;
  uint16_t f_leap_status;
  tTimeval f_ref_time;
  tFloat f_current_correction;
  tFloat f_last_offset;
  tFloat f_rms_offset;
  tFloat f_freq_ppm;
  tFloat f_resid_freq_ppm;
  tFloat f_skew_ppm;
  tFloat f_root_delay;
  tFloat f_root_dispersion;
  tFloat f_last_update_interval;
} tChrony_Resp_Tracking;

typedef struct ATTRIB_PACKED {
  struct {
    uint8_t f_version;
    uint8_t f_type;
    uint8_t f_dummy0;
    uint8_t f_dummy1;
    uint16_t f_cmd;
    uint16_t f_reply;
    uint16_t f_status;
    uint16_t f_dummy2;
    uint16_t f_dummy3;
    uint16_t f_dummy4;
    uint32_t f_seq;
    uint32_t f_dummy5;
    uint32_t f_dummy6;
  } header; /* Packed: 28 Bytes */

  union {
    tChrony_Resp_N_Sources n_sources;
    tChrony_Resp_Source_data source_data;
    tChrony_Resp_Source_stats source_stats;
    tChrony_Resp_Tracking tracking;
  } body;

  uint8_t padding[1024];
} tChrony_Response;

typedef struct {
  int version; /* 1 to 4: version of the RPY_SERVER_STATS reply */
  uint64_t ntp_hits;
  uint64_t nke_hits;
  uint64_t cmd_hits;
  uint64_t ntp_drops;
  uint64_t nke_drops;
  uint64_t cmd_drops;
  uint64_t log_drops;
  uint64_t ntp_auth_hits;
  uint64_t ntp_interleaved_hits;
  uint64_t ntp_timestamps;
  uint64_t ntp_span_seconds;
  uint64_t ntp_daemon_rx_timestamps;
  uint64_t ntp_daemon_tx_timestamps;
  uint64_t ntp_kernel_rx_timestamps;
  uint64_t ntp_kernel_tx_timestamps;
  uint64_t ntp_hw_rx_timestamps;
  uint64_t ntp_hw_tx_timestamps;
} chrony_server_stats_t;

typedef struct {
  uint32_t ntp_hits;
  uint32_t nke_hits;
  uint32_t cmd_hits;
  uint32_t ntp_drops;
  uint32_t nke_drops;
  uint32_t cmd_drops;
  int8_t ntp_interval; /* log2 of the mean interval in seconds */
  uint32_t last_ntp_hit_ago;
  uint32_t last_nke_hit_ago;
  uint32_t last_cmd_hit_ago;
} chrony_client_t;

/* The bucket bounds of chrony_exporter, so that the values agree. */
static double const chrony_time_buckets[] = {1,    5,    30,    60,   300,
                                             1800, 3600, 21600, 86400};
static double const chrony_drop_buckets[] = {0, 1, 2, 5, 10, 50, 100};

/* chrony_distribution_t counts values in cumulative buckets: buckets[i] is the
 * number of values less than or equal to the bound i. */
typedef struct {
  uint64_t total;
  uint64_t buckets[STATIC_ARRAY_SIZE(chrony_time_buckets)];
} chrony_distribution_t;

/* The values of RPY_NTP_DATA that the plugin reports. */
typedef struct {
  double offset;
  double peer_delay;
  double peer_dispersion;
  double response_time;
  double jitter_asymmetry;
} chrony_ntp_data_t;

typedef struct {
  uint16_t mode;
  uint16_t key_type;
  uint32_t key_id;
  uint16_t key_length; /* bits */
  uint16_t ke_attempts;
  uint32_t last_ke_ago; /* seconds */
  uint16_t cookies;
  uint16_t cookie_length; /* bytes */
  uint16_t nak;
} chrony_auth_data_t;

typedef struct {
  uint64_t ntp_clients;
  uint64_t nts_clients;
  chrony_distribution_t last_request;
  chrony_distribution_t interval;
  chrony_distribution_t drops;
} chrony_clients_stats_t;

enum {
  FAM_CHRONY_CLOCK_MODE = 0,
  FAM_CHRONY_CLOCK_LAST_MEAS,
  FAM_CHRONY_CLOCK_LAST_UPDATE,
  FAM_CHRONY_CLOCK_REACHABILITY,
  FAM_CHRONY_CLOCK_SKEW,
  FAM_CHRONY_CLOCK_STATE,
  FAM_CHRONY_CLOCK_STRATUM,
  FAM_CHRONY_FREQUENCY_ERROR,
  FAM_CHRONY_ROOT_DELAY,
  FAM_CHRONY_ROOT_DISPERSION,
  FAM_CHRONY_TIME_OFFSET_NTP,
  FAM_CHRONY_TIME_OFFSET_RMS,
  FAM_CHRONY_TIME_OFFSET,
  FAM_CHRONY_TIME_REF,
  FAM_CHRONY_SERVER_NTP_REQUESTS,
  FAM_CHRONY_SERVER_COMMAND_REQUESTS,
  FAM_CHRONY_SERVER_NTS_KE_CONNECTIONS,
  FAM_CHRONY_SERVER_CLIENT_LOG_DROPPED,
  FAM_CHRONY_SERVER_TIMESTAMPS_HELD,
  FAM_CHRONY_SERVER_TIMESTAMPS_SPAN,
  FAM_CHRONY_SERVER_RESPONSES_TIMESTAMPED,
  FAM_CHRONY_SERVER_CLIENTS,
  FAM_CHRONY_SERVER_CLIENTS_LAST_REQUEST,
  FAM_CHRONY_SERVER_CLIENTS_INTERVAL,
  FAM_CHRONY_SERVER_CLIENTS_DROPS,
  FAM_CHRONY_TRACKING_FREQUENCY_RESIDUAL,
  FAM_CHRONY_TRACKING_LEAP_STATUS,
  FAM_CHRONY_TRACKING_REFERENCE,
  FAM_CHRONY_SOURCE_POLL_INTERVAL,
  FAM_CHRONY_SOURCE_LAST_SAMPLE_OFFSET,
  FAM_CHRONY_SOURCE_LAST_SAMPLE_ERROR,
  FAM_CHRONY_SOURCE_SAMPLES,
  FAM_CHRONY_SOURCE_RUNS,
  FAM_CHRONY_SOURCE_SAMPLES_SPAN,
  FAM_CHRONY_SOURCE_STDDEV,
  FAM_CHRONY_SOURCE_OFFSET_ESTIMATED,
  FAM_CHRONY_SOURCE_NTP_PEER_OFFSET,
  FAM_CHRONY_SOURCE_NTP_PEER_DELAY,
  FAM_CHRONY_SOURCE_NTP_PEER_DISPERSION,
  FAM_CHRONY_SOURCE_NTP_RESPONSE_TIME,
  FAM_CHRONY_SOURCE_NTP_JITTER_ASYMMETRY,
  FAM_CHRONY_SOURCE_AUTH_INFO,
  FAM_CHRONY_SOURCE_AUTH_KEY_LENGTH,
  FAM_CHRONY_SOURCE_AUTH_KE_ATTEMPTS,
  FAM_CHRONY_SOURCE_AUTH_LAST_KE_AGE,
  FAM_CHRONY_SOURCE_AUTH_COOKIES,
  FAM_CHRONY_SOURCE_AUTH_COOKIE_LENGTH,
  FAM_CHRONY_SOURCE_AUTH_NAK,
  FAM_CHRONY_MAX,
};

/*****************************************************************************/
/* Internal functions */
/*****************************************************************************/

/* connect_client code adapted from:
 * http://long.ccaba.upc.edu/long/045Guidelines/eva/ipv6.html#daytimeClient6 */
/* License granted by Eva M Castro via e-mail on 2016-02-18 under the terms of
 * GPLv3 */
static int connect_client(const char *p_hostname, const char *p_service,
                          int p_family, int p_socktype) {
  struct addrinfo *res, *ressave;
  int n, sockfd;

  struct addrinfo ai_hints = {.ai_family = p_family, .ai_socktype = p_socktype};

  n = getaddrinfo(p_hostname, p_service, &ai_hints, &res);

  if (n < 0) {
    ERROR(PLUGIN_NAME ": getaddrinfo error:: [%s]", gai_strerror(n));
    return -1;
  }

  ressave = res;

  sockfd = -1;
  while (res) {
    sockfd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);

    if (!(sockfd < 0)) {
      if (connect(sockfd, res->ai_addr, res->ai_addrlen) == 0) {
        /* Success */
        break;
      }

      close(sockfd);
      sockfd = -1;
    }
    res = res->ai_next;
  }

  freeaddrinfo(ressave);
  return sockfd;
}

/* niptoha code originally from:
 * git://git.tuxfamily.org/gitroot/chrony/chrony.git:util.c */
/* Original code licensed as GPLv2, by Richard P. Purnow, Miroslav Lichvar */
/* Original name: char * UTI_IPToString(IPAddr *addr)*/
static char *niptoha(const tChrony_IPAddr *addr, char *p_buf,
                     size_t p_buf_size) {
  int rc = 1;
  unsigned long a, b, c, d, ip;

  switch (ntohs(addr->f_family)) {
  case IPADDR_UNSPEC:
    rc = snprintf(p_buf, p_buf_size, "[UNSPEC]");
    break;
  case IPADDR_INET4:
    ip = ntohl(addr->addr.ip4);
    a = (ip >> 24) & 0xff;
    b = (ip >> 16) & 0xff;
    c = (ip >> 8) & 0xff;
    d = (ip >> 0) & 0xff;
    rc = snprintf(p_buf, p_buf_size, "%ld.%ld.%ld.%ld", a, b, c, d);
    break;
  case IPADDR_INET6: {
    const char *rp = inet_ntop(AF_INET6, addr->addr.ip6, p_buf, p_buf_size);
    if (rp == NULL) {
      ERROR(PLUGIN_NAME ": Error converting ipv6 address to string. Errno = %d",
            errno);
      rc = snprintf(p_buf, p_buf_size, "[UNKNOWN]");
    }
    break;
  }
  default:
    rc = snprintf(p_buf, p_buf_size, "[UNKNOWN]");
  }
  assert(rc > 0);
  return p_buf;
}

static void nreftostr(uint32_t nrefid, char *p_buf, size_t p_buf_size) {
  size_t j = 0;

  for (int i = 0; i < 4; i++) {
    int c = ntohl(nrefid) << i * 8 >> 24;
    if (!isalnum(c) || j + 1 >= p_buf_size)
      continue;
    p_buf[j++] = c;
  }
  if (j < p_buf_size)
    p_buf[j] = '\0';
}

static int chrony_set_timeout(void) {
  /* Set the socket's  timeout to g_chrony_timeout; a value of 0 signals
   * infinite timeout */
  /* Returns 0 on success, !0 on error (check errno) */

  struct timeval tv;
  tv.tv_sec = g_chrony_timeout;
  tv.tv_usec = 0;

  assert(g_chrony_socket >= 0);
  if (setsockopt(g_chrony_socket, SOL_SOCKET, SO_RCVTIMEO, (char *)&tv,
                 sizeof(struct timeval)) < 0) {
    return CHRONY_RC_FAIL;
  }
  return CHRONY_RC_OK;
}

/* chrony_connect_unix connects to the unix command socket of chronyd. chronyd
 * sends its replies to the address of the client, thus the client must bind
 * its own socket. As chronyc does, the plugin binds this socket in the
 * directory of the chronyd socket. */
static int chrony_connect_unix(void) {
  struct sockaddr_un remote = {.sun_family = AF_UNIX};
  if (strlen(g_chrony_socket_path) >= sizeof(remote.sun_path)) {
    ERROR(PLUGIN_NAME ": Socket path is too long: %s", g_chrony_socket_path);
    return -1;
  }
  sstrncpy(remote.sun_path, g_chrony_socket_path, sizeof(remote.sun_path));

  char dir[sizeof(remote.sun_path)];
  sstrncpy(dir, g_chrony_socket_path, sizeof(dir));
  char *slash = strrchr(dir, '/');
  if (slash == NULL)
    sstrncpy(dir, ".", sizeof(dir));
  else if (slash == dir)
    slash[1] = '\0';
  else
    slash[0] = '\0';

  struct sockaddr_un local = {.sun_family = AF_UNIX};
  int status = ssnprintf(local.sun_path, sizeof(local.sun_path),
                         "%s/collectd.%d.sock", dir, (int)getpid());
  if (status < 0 || (size_t)status >= sizeof(local.sun_path)) {
    ERROR(PLUGIN_NAME ": Local socket path is too long (directory %s)", dir);
    return -1;
  }

  int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
  if (fd < 0) {
    ERROR(PLUGIN_NAME ": socket(AF_UNIX) failed: %s", STRERRNO);
    return -1;
  }

  /* Remove a stale socket of an earlier process with the same PID. */
  unlink(local.sun_path);
  if (bind(fd, (struct sockaddr *)&local, sizeof(local)) != 0) {
    ERROR(PLUGIN_NAME ": bind(%s) failed: %s", local.sun_path, STRERRNO);
    close(fd);
    return -1;
  }
  sstrncpy(g_chrony_local_path, local.sun_path, sizeof(g_chrony_local_path));

  /* chronyd can drop its root privileges. Let it send the reply to our
   * socket. chronyc does the same. */
  if (chmod(local.sun_path, 0666) != 0) {
    WARNING(PLUGIN_NAME ": chmod(%s) failed: %s", local.sun_path, STRERRNO);
  }

  if (connect(fd, (struct sockaddr *)&remote, sizeof(remote)) != 0) {
    ERROR(PLUGIN_NAME ": connect(%s) failed: %s", remote.sun_path, STRERRNO);
    close(fd);
    unlink(g_chrony_local_path);
    g_chrony_local_path[0] = '\0';
    return -1;
  }

  return fd;
}

static int chrony_connect(void) {
  /* Connects to the chrony daemon */
  /* Returns 0 on success, !0 on error (check errno) */
  int socket;

  if (g_chrony_timeout < 0) {
    g_chrony_timeout = CHRONY_DEFAULT_TIMEOUT;
  }

  if (g_chrony_socket_path != NULL) {
    DEBUG(PLUGIN_NAME ": Connecting to %s", g_chrony_socket_path);
    socket = chrony_connect_unix();
    if (socket < 0)
      return CHRONY_RC_FAIL;
    g_chrony_socket = socket;
    if (chrony_set_timeout()) {
      ERROR(PLUGIN_NAME ": Error setting timeout to %llds. Errno = %d",
            (long long)g_chrony_timeout, errno);
      return CHRONY_RC_FAIL;
    }
    return CHRONY_RC_OK;
  }

  if (g_chrony_host == NULL) {
    g_chrony_host = strdup(CHRONY_DEFAULT_HOST);
    if (g_chrony_host == NULL) {
      ERROR(PLUGIN_NAME ": Error duplicating chrony host name");
      return CHRONY_RC_FAIL;
    }
  }
  if (g_chrony_port == NULL) {
    g_chrony_port = strdup(CHRONY_DEFAULT_PORT);
    if (g_chrony_port == NULL) {
      ERROR(PLUGIN_NAME ": Error duplicating chrony port string");
      return CHRONY_RC_FAIL;
    }
  }
  DEBUG(PLUGIN_NAME ": Connecting to %s:%s", g_chrony_host, g_chrony_port);
  socket = connect_client(g_chrony_host, g_chrony_port, AF_UNSPEC, SOCK_DGRAM);
  if (socket < 0) {
    ERROR(PLUGIN_NAME ": Error connecting to daemon. Errno = %d", errno);
    return CHRONY_RC_FAIL;
  }
  DEBUG(PLUGIN_NAME ": Connected");
  g_chrony_socket = socket;

  if (chrony_set_timeout()) {
    ERROR(PLUGIN_NAME ": Error setting timeout to %llds. Errno = %d",
          (long long)g_chrony_timeout, errno);
    return CHRONY_RC_FAIL;
  }
  return CHRONY_RC_OK;
}

/* chrony_disconnect closes the socket. The next query connects again. This
 * is necessary when chronyd restarts and creates a new unix socket. */
static void chrony_disconnect(void) {
  if (g_chrony_is_connected != 0) {
    close(g_chrony_socket);
    g_chrony_socket = -1;
    g_chrony_is_connected = 0;
  }
  if (g_chrony_local_path[0] != '\0') {
    unlink(g_chrony_local_path);
    g_chrony_local_path[0] = '\0';
  }
}

static int chrony_send_request(const tChrony_Request *p_req,
                               size_t p_req_size) {
  if (send(g_chrony_socket, p_req, p_req_size, 0) < 0) {
    ERROR(PLUGIN_NAME ": Error sending packet. Errno = %d", errno);
    chrony_disconnect();
    return CHRONY_RC_FAIL;
  }
  return CHRONY_RC_OK;
}

static int chrony_recv_response(tChrony_Response *p_resp,
                                size_t p_resp_max_size, size_t *p_resp_size) {
  ssize_t rc = recv(g_chrony_socket, p_resp, p_resp_max_size, 0);
  if (rc <= 0) {
    ERROR(PLUGIN_NAME ": Error receiving packet: %s (%d)", strerror(errno),
          errno);
    return CHRONY_RC_FAIL;
  } else {
    *p_resp_size = rc;
    return CHRONY_RC_OK;
  }
}

static void chrony_flush_recv_queue(void) {
  char buf[1];

  if (g_chrony_is_connected) {
    while (recv(g_chrony_socket, buf, sizeof(buf), MSG_DONTWAIT) > 0)
      ;
  }
}

static int chrony_check_connection(void) {
  /* Check connection. We simply perform one try as collectd already handles
   * retries */
  if (g_chrony_is_connected == 0) {
    if (chrony_connect() == CHRONY_RC_OK) {
      g_chrony_is_connected = 1;
    } else {
      ERROR(PLUGIN_NAME ": Unable to connect. Errno = %d", errno);
      return CHRONY_RC_FAIL;
    }
  }
  return CHRONY_RC_OK;
}

static int chrony_query(const int p_command, tChrony_Request *p_req,
                        tChrony_Response *p_resp, size_t *p_resp_size) {
  assert(p_req);
  assert(p_resp);
  assert(p_resp_size);

  if (chrony_check_connection() != CHRONY_RC_OK)
    return CHRONY_RC_FAIL;

  do {
    int valid_command = 0;
    size_t req_size = sizeof(p_req->header) + sizeof(p_req->padding);
    size_t resp_size = sizeof(p_resp->header);
    uint16_t resp_code = RPY_NULL;
    switch (p_command) {
    case REQ_TRACKING:
      req_size += sizeof(p_req->body.tracking);
      resp_size += sizeof(p_resp->body.tracking);
      resp_code = RPY_TRACKING;
      valid_command = 1;
      break;
    case REQ_N_SOURCES:
      req_size += sizeof(p_req->body.n_sources);
      resp_size += sizeof(p_resp->body.n_sources);
      resp_code = RPY_N_SOURCES;
      valid_command = 1;
      break;
    case REQ_SOURCE_DATA:
      req_size += sizeof(p_req->body.source_data);
      resp_size += sizeof(p_resp->body.source_data);
      resp_code = RPY_SOURCE_DATA;
      valid_command = 1;
      break;
    case REQ_SOURCE_STATS:
      req_size += sizeof(p_req->body.source_stats);
      resp_size += sizeof(p_resp->body.source_stats);
      resp_code = RPY_SOURCE_STATS;
      valid_command = 1;
      break;
    default:
      ERROR(PLUGIN_NAME ": Unknown request command (Was: %d)", p_command);
      break;
    }

    if (valid_command == 0)
      break;

    uint32_t seq_nr = rand_r(&g_chrony_rand);
    p_req->header.f_cmd = htons(p_command);
    p_req->header.f_cmd_try = 0;
    p_req->header.f_seq = seq_nr;

    DEBUG(PLUGIN_NAME ": Sending request (.cmd = %d, .seq = %d)", p_command,
          seq_nr);
    if (chrony_send_request(p_req, req_size) != 0)
      break;

    DEBUG(PLUGIN_NAME ": Waiting for response");
    if (chrony_recv_response(p_resp, resp_size, p_resp_size) != 0)
      break;

    DEBUG(PLUGIN_NAME ": Received response: .version = %u, .type = %u, .cmd = "
                      "%u, .reply = %u, .status = %u, .seq = %u",
          p_resp->header.f_version, p_resp->header.f_type,
          ntohs(p_resp->header.f_cmd), ntohs(p_resp->header.f_reply),
          ntohs(p_resp->header.f_status), p_resp->header.f_seq);

    if (p_resp->header.f_version != p_req->header.f_version) {
      ERROR(PLUGIN_NAME ": Wrong protocol version (Was: %d, expected: %d)",
            p_resp->header.f_version, p_req->header.f_version);
      return CHRONY_RC_FAIL;
    }
    if (p_resp->header.f_type != PKT_TYPE_CMD_REPLY) {
      ERROR(PLUGIN_NAME ": Wrong packet type (Was: %d, expected: %d)",
            p_resp->header.f_type, PKT_TYPE_CMD_REPLY);
      return CHRONY_RC_FAIL;
    }
    if (p_resp->header.f_seq != seq_nr) {
      /* FIXME: Implement sequence number handling */
      ERROR(PLUGIN_NAME ": Unexpected sequence number (Was: %d, expected: %d)",
            p_resp->header.f_seq, p_req->header.f_seq);
      return CHRONY_RC_FAIL;
    }
    if (p_resp->header.f_cmd != p_req->header.f_cmd) {
      ERROR(PLUGIN_NAME ": Wrong reply command (Was: %d, expected: %d)",
            p_resp->header.f_cmd, p_req->header.f_cmd);
      return CHRONY_RC_FAIL;
    }

    if (ntohs(p_resp->header.f_reply) != resp_code) {
      ERROR(PLUGIN_NAME ": Wrong reply code (Was: %d, expected: %d)",
            ntohs(p_resp->header.f_reply), resp_code);
      return CHRONY_RC_FAIL;
    }

    switch (p_resp->header.f_status) {
    case STT_SUCCESS:
      DEBUG(PLUGIN_NAME ": Reply packet status STT_SUCCESS");
      break;
    default:
      ERROR(PLUGIN_NAME
            ": Reply packet contains error status: %d (expected: %d)",
            p_resp->header.f_status, STT_SUCCESS);
      return CHRONY_RC_FAIL;
    }

    /* Good result */
    return CHRONY_RC_OK;
  } while (0);

  /* Some error occured */
  return CHRONY_RC_FAIL;
}

static void chrony_init_req(tChrony_Request *p_req) {
  memset(p_req, 0, sizeof(*p_req));
  p_req->header.f_version = PROTO_VERSION_NUMBER;
  p_req->header.f_type = PKT_TYPE_CMD_REQUEST;
  p_req->header.f_dummy0 = 0;
  p_req->header.f_dummy1 = 0;
  p_req->header.f_dummy2 = 0;
  p_req->header.f_dummy3 = 0;
}

/* ntohf code originally from:
 * git://git.tuxfamily.org/gitroot/chrony/chrony.git:util.c */
/* Original code licensed as GPLv2, by Richard P. Purnow, Miroslav Lichvar */
/* Original name: double UTI_tFloatNetworkToHost(tFloat f) */
static double ntohf(tFloat p_float) {
  /* Convert tFloat in Network-bit-order to double in host-bit-order */

#define FLOAT_EXP_BITS 7
#define FLOAT_EXP_MIN (-(1 << (FLOAT_EXP_BITS - 1)))
#define FLOAT_EXP_MAX (-FLOAT_EXP_MIN - 1)
#define FLOAT_COEF_BITS ((int)sizeof(int32_t) * 8 - FLOAT_EXP_BITS)
#define FLOAT_COEF_MIN (-(1 << (FLOAT_COEF_BITS - 1)))
#define FLOAT_COEF_MAX (-FLOAT_COEF_MIN - 1)

  int32_t exp, coef;
  uint32_t uval;

  uval = ntohl(p_float.value);
  exp = (uval >> FLOAT_COEF_BITS);
  if (exp >= 1 << (FLOAT_EXP_BITS - 1))
    exp -= 1 << FLOAT_EXP_BITS;
  exp -= FLOAT_COEF_BITS;

  /* coef = (x << FLOAT_EXP_BITS) >> FLOAT_EXP_BITS; */
  coef = uval % (1U << FLOAT_COEF_BITS);
  if (coef >= 1 << (FLOAT_COEF_BITS - 1))
    coef -= 1 << FLOAT_COEF_BITS;

  return coef * pow(2.0, exp);
}

/* The chrony_get_* functions read values in network byte order from a
 * buffer without alignment requirements. */
static uint32_t chrony_get_u32(uint8_t const *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t chrony_get_u64(uint8_t const *p) {
  return ((uint64_t)chrony_get_u32(p) << 32) | (uint64_t)chrony_get_u32(p + 4);
}

static uint16_t chrony_get_u16(uint8_t const *p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void chrony_put_u32(uint8_t *p, uint32_t v) {
  uint32_t n = htonl(v);
  memcpy(p, &n, sizeof(n));
}

/* chrony_query_raw sends the command "command" with the command specific data
 * "req_data" and receives the reply. On success, it stores the reply code,
 * the status and the data of the reply without the header. The caller must
 * check the status. "reply_data" must have space for CHRONY_MAX_REPLY_DATA
 * bytes. */
static int chrony_query_raw(uint16_t command, uint8_t const *req_data,
                            size_t req_data_len, uint16_t *reply_code,
                            uint16_t *status, uint8_t *reply_data,
                            size_t *reply_data_len) {
  if (chrony_check_connection() != CHRONY_RC_OK)
    return CHRONY_RC_FAIL;

  uint8_t req[CHRONY_REQUEST_SIZE] = {
      [0] = PROTO_VERSION_NUMBER,
      [1] = PKT_TYPE_CMD_REQUEST,
  };
  if (req_data_len > sizeof(req) - CHRONY_REQUEST_HEADER_SIZE) {
    ERROR(PLUGIN_NAME ": Request data too long (%zu bytes)", req_data_len);
    return CHRONY_RC_FAIL;
  }
  uint16_t cmd = htons(command);
  memcpy(req + 4, &cmd, sizeof(cmd));
  uint32_t seq = rand_r(&g_chrony_rand);
  memcpy(req + 8, &seq, sizeof(seq));
  if (req_data_len > 0)
    memcpy(req + CHRONY_REQUEST_HEADER_SIZE, req_data, req_data_len);

  if (send(g_chrony_socket, req, sizeof(req), 0) < 0) {
    ERROR(PLUGIN_NAME ": Error sending packet: %s", STRERRNO);
    chrony_disconnect();
    return CHRONY_RC_FAIL;
  }

  uint8_t reply[CHRONY_REQUEST_SIZE];
  ssize_t n = recv(g_chrony_socket, reply, sizeof(reply), 0);
  if (n < 0) {
    ERROR(PLUGIN_NAME ": Error receiving packet: %s", STRERRNO);
    return CHRONY_RC_FAIL;
  }
  if ((size_t)n < CHRONY_REPLY_HEADER_SIZE) {
    ERROR(PLUGIN_NAME ": Reply too short (%zd bytes)", n);
    return CHRONY_RC_FAIL;
  }
  if (reply[0] != PROTO_VERSION_NUMBER || reply[1] != PKT_TYPE_CMD_REPLY) {
    ERROR(PLUGIN_NAME ": Unexpected reply (version %u, type %u)", reply[0],
          reply[1]);
    return CHRONY_RC_FAIL;
  }
  if (memcmp(reply + 4, &cmd, sizeof(cmd)) != 0 ||
      memcmp(reply + 16, &seq, sizeof(seq)) != 0) {
    ERROR(PLUGIN_NAME ": Reply does not match the request (command %u)",
          command);
    return CHRONY_RC_FAIL;
  }

  *reply_code = chrony_get_u16(reply + 6);
  *status = chrony_get_u16(reply + 8);
  *reply_data_len = (size_t)n - CHRONY_REPLY_HEADER_SIZE;
  memcpy(reply_data, reply + CHRONY_REPLY_HEADER_SIZE, *reply_data_len);
  return CHRONY_RC_OK;
}

/* chrony_parse_server_stats parses the data of a RPY_SERVER_STATS reply.
 * Versions 1 to 3 have 32 bit counters, version 4 has 64 bit counters. */
static int chrony_parse_server_stats(uint16_t reply_code, uint8_t const *data,
                                     size_t len, chrony_server_stats_t *s) {
  *s = (chrony_server_stats_t){0};

  if (reply_code == RPY_SERVER_STATS) {
    if (len < 5 * sizeof(uint32_t))
      return CHRONY_RC_FAIL;
    s->version = 1;
    s->ntp_hits = chrony_get_u32(data);
    s->cmd_hits = chrony_get_u32(data + 4);
    s->ntp_drops = chrony_get_u32(data + 8);
    s->cmd_drops = chrony_get_u32(data + 12);
    s->log_drops = chrony_get_u32(data + 16);
    return CHRONY_RC_OK;
  }

  /* The order of the fields in RPY_SERVER_STATS2, 3 and 4. */
  uint64_t *fields[] = {
      &s->ntp_hits,
      &s->nke_hits,
      &s->cmd_hits,
      &s->ntp_drops,
      &s->nke_drops,
      &s->cmd_drops,
      &s->log_drops,
      &s->ntp_auth_hits,
      &s->ntp_interleaved_hits,
      &s->ntp_timestamps,
      &s->ntp_span_seconds,
      &s->ntp_daemon_rx_timestamps,
      &s->ntp_daemon_tx_timestamps,
      &s->ntp_kernel_rx_timestamps,
      &s->ntp_kernel_tx_timestamps,
      &s->ntp_hw_rx_timestamps,
      &s->ntp_hw_tx_timestamps,
  };

  size_t fields_num;
  size_t field_size;
  switch (reply_code) {
  case RPY_SERVER_STATS2:
    s->version = 2;
    fields_num = 8;
    field_size = sizeof(uint32_t);
    break;
  case RPY_SERVER_STATS3:
    s->version = 3;
    fields_num = 11;
    field_size = sizeof(uint32_t);
    break;
  case RPY_SERVER_STATS4:
    s->version = 4;
    fields_num = STATIC_ARRAY_SIZE(fields);
    field_size = sizeof(uint64_t);
    break;
  default:
    ERROR(PLUGIN_NAME ": Unexpected server stats reply %u", reply_code);
    return CHRONY_RC_FAIL;
  }

  if (len < fields_num * field_size) {
    ERROR(PLUGIN_NAME ": Server stats reply too short (%zu bytes)", len);
    return CHRONY_RC_FAIL;
  }
  for (size_t i = 0; i < fields_num; i++) {
    uint8_t const *p = data + i * field_size;
    *fields[i] = (field_size == sizeof(uint64_t)) ? chrony_get_u64(p)
                                                  : chrony_get_u32(p);
  }
  return CHRONY_RC_OK;
}

/* chrony_parse_clients parses the data of a RPY_CLIENT_ACCESSES_BY_INDEX3
 * reply. "clients" must have space for CHRONY_MAX_CLIENT_ACCESSES records. */
static int chrony_parse_clients(uint8_t const *data, size_t len,
                                uint32_t *n_indices, uint32_t *next_index,
                                chrony_client_t *clients, size_t *clients_num) {
  if (len < CHRONY_CLIENTS_HEADER_SIZE) {
    ERROR(PLUGIN_NAME ": Clients reply too short (%zu bytes)", len);
    return CHRONY_RC_FAIL;
  }
  uint32_t n = chrony_get_u32(data + 8);
  if (n > CHRONY_MAX_CLIENT_ACCESSES ||
      len < CHRONY_CLIENTS_HEADER_SIZE + n * CHRONY_CLIENT_SIZE) {
    ERROR(PLUGIN_NAME ": Invalid clients reply (%" PRIu32
                      " clients, %zu bytes)",
          n, len);
    return CHRONY_RC_FAIL;
  }

  *n_indices = chrony_get_u32(data);
  *next_index = chrony_get_u32(data + 4);
  for (uint32_t i = 0; i < n; i++) {
    /* The record starts with the IP address of the client (20 bytes). The
     * plugin does not use it. */
    uint8_t const *p =
        data + CHRONY_CLIENTS_HEADER_SIZE + (size_t)i * CHRONY_CLIENT_SIZE;
    clients[i] = (chrony_client_t){
        .ntp_hits = chrony_get_u32(p + 20),
        .nke_hits = chrony_get_u32(p + 24),
        .cmd_hits = chrony_get_u32(p + 28),
        .ntp_drops = chrony_get_u32(p + 32),
        .nke_drops = chrony_get_u32(p + 36),
        .cmd_drops = chrony_get_u32(p + 40),
        .ntp_interval = (int8_t)p[44],
        .last_ntp_hit_ago = chrony_get_u32(p + 48),
        .last_nke_hit_ago = chrony_get_u32(p + 52),
        .last_cmd_hit_ago = chrony_get_u32(p + 56),
    };
  }
  *clients_num = n;
  return CHRONY_RC_OK;
}

static void chrony_distribution_add(chrony_distribution_t *d,
                                    double const *bounds, size_t bounds_num,
                                    double value) {
  d->total++;
  for (size_t i = 0; i < bounds_num; i++) {
    if (value <= bounds[i])
      d->buckets[i]++;
  }
}

/* chrony_clients_add adds one client to the statistics. It uses the rules of
 * chrony_exporter, so that the values agree. */
static void chrony_clients_add(chrony_clients_stats_t *s,
                               chrony_client_t const *c) {
  if (c->nke_hits > 0)
    s->nts_clients++;
  else
    s->ntp_clients++;

  if (c->ntp_hits > 0 || c->ntp_drops > 0)
    chrony_distribution_add(&s->drops, chrony_drop_buckets,
                            STATIC_ARRAY_SIZE(chrony_drop_buckets),
                            (double)c->ntp_drops);

  if (c->ntp_hits == 0)
    return;

  if (c->last_ntp_hit_ago != CHRONY_LAST_HIT_NEVER)
    chrony_distribution_add(&s->last_request, chrony_time_buckets,
                            STATIC_ARRAY_SIZE(chrony_time_buckets),
                            (double)c->last_ntp_hit_ago);

  if (c->ntp_interval < CHRONY_NTP_INTERVAL_NONE)
    chrony_distribution_add(&s->interval, chrony_time_buckets,
                            STATIC_ARRAY_SIZE(chrony_time_buckets),
                            pow(2.0, c->ntp_interval));
}

/* chrony_clients_done returns true when the paging through the client log is
 * complete. It also returns true when chronyd makes no progress, so that a
 * wrong reply cannot cause an endless loop. */
static bool chrony_clients_done(uint32_t first_index, uint32_t next_index,
                                uint32_t n_indices) {
  return next_index >= n_indices || next_index <= first_index;
}

static double chrony_get_float(uint8_t const *p) {
  tFloat f;
  memcpy(&f.value, p, sizeof(f.value));
  return ntohf(f);
}

/* chrony_parse_ntp_data parses the data of a RPY_NTP_DATA or RPY_NTP_DATA2
 * reply. Both versions have the same layout up to the values that the plugin
 * uses. */
static int chrony_parse_ntp_data(uint8_t const *data, size_t len,
                                 chrony_ntp_data_t *d) {
  /* remote_addr (20), local_addr (20), remote_port (2), leap, version, mode,
   * stratum, poll, precision, root_delay, root_dispersion, ref_id,
   * ref_time (12), then the values below. */
  if (len < 92) {
    ERROR(PLUGIN_NAME ": NTP data reply too short (%zu bytes)", len);
    return CHRONY_RC_FAIL;
  }
  *d = (chrony_ntp_data_t){
      .offset = chrony_get_float(data + 72),
      .peer_delay = chrony_get_float(data + 76),
      .peer_dispersion = chrony_get_float(data + 80),
      .response_time = chrony_get_float(data + 84),
      .jitter_asymmetry = chrony_get_float(data + 88),
  };
  return CHRONY_RC_OK;
}

/* chrony_parse_auth_data parses the data of a RPY_AUTH_DATA reply. */
static int chrony_parse_auth_data(uint8_t const *data, size_t len,
                                  chrony_auth_data_t *d) {
  if (len < 22) {
    ERROR(PLUGIN_NAME ": Authentication data reply too short (%zu bytes)", len);
    return CHRONY_RC_FAIL;
  }
  *d = (chrony_auth_data_t){
      .mode = chrony_get_u16(data),
      .key_type = chrony_get_u16(data + 2),
      .key_id = chrony_get_u32(data + 4),
      .key_length = chrony_get_u16(data + 8),
      .ke_attempts = chrony_get_u16(data + 10),
      .last_ke_ago = chrony_get_u32(data + 12),
      .cookies = chrony_get_u16(data + 16),
      .cookie_length = chrony_get_u16(data + 18),
      .nak = chrony_get_u16(data + 20),
  };
  return CHRONY_RC_OK;
}

/* chrony_leap_status_name returns the name of a leap status (NTP_Leap in
 * chrony/ntp.h), or NULL for an unknown value. */
static char const *chrony_leap_status_name(uint16_t leap_status) {
  static char const *const names[] = {"normal", "insert", "delete",
                                      "unsynchronised"};
  if (leap_status >= STATIC_ARRAY_SIZE(names))
    return NULL;
  return names[leap_status];
}

static char const *chrony_auth_mode_name(uint16_t mode) {
  switch (mode) {
  case 0:
    return "none";
  case 1:
    return "symmetric";
  case 2:
    return "nts";
  default:
    return "unknown";
  }
}

static int chrony_init_seq(void) {
  /* Initialize the sequence number generator from /dev/urandom */
  /* Fallbacks: /dev/random and time(NULL) */

  int fh;

  /* Try urandom */
  fh = open(URAND_DEVICE_PATH, O_RDONLY);
  if (fh >= 0) {
    ssize_t rc = read(fh, &g_chrony_rand, sizeof(g_chrony_rand));
    if (rc != sizeof(g_chrony_rand)) {
      ERROR(PLUGIN_NAME ": Reading from random source \'%s\'failed: %s (%d)",
            URAND_DEVICE_PATH, strerror(errno), errno);
      close(fh);
      return CHRONY_RC_FAIL;
    }
    close(fh);
    DEBUG(PLUGIN_NAME ": Seeding RNG from " URAND_DEVICE_PATH);
  } else {
    if (errno == ENOENT) {
      /* URAND_DEVICE_PATH device not found. Try RAND_DEVICE_PATH as fall-back
       */
      fh = open(RAND_DEVICE_PATH, O_RDONLY);
      if (fh >= 0) {
        ssize_t rc = read(fh, &g_chrony_rand, sizeof(g_chrony_rand));
        if (rc != sizeof(g_chrony_rand)) {
          ERROR(PLUGIN_NAME
                ": Reading from random source \'%s\'failed: %s (%d)",
                RAND_DEVICE_PATH, strerror(errno), errno);
          close(fh);
          return CHRONY_RC_FAIL;
        }
        close(fh);
        DEBUG(PLUGIN_NAME ": Seeding RNG from " RAND_DEVICE_PATH);
      } else {
        /* Error opening RAND_DEVICE_PATH. Try time(NULL) as fall-back */
        DEBUG(PLUGIN_NAME ": Seeding RNG from time(NULL)");
        g_chrony_rand = time(NULL) ^ getpid();
      }
    } else {
      ERROR(PLUGIN_NAME ": Opening random source \'%s\' failed: %s (%d)",
            URAND_DEVICE_PATH, strerror(errno), errno);
      return CHRONY_RC_FAIL;
    }
  }

  return CHRONY_RC_OK;
}

/*****************************************************************************/
/* Exported functions */
/*****************************************************************************/
static int chrony_config(const char *p_key, const char *p_value) {
  assert(p_key);
  assert(p_value);

  /* Parse config variables */
  if (strcasecmp(p_key, CONFIG_KEY_HOST) == 0) {
    if (g_chrony_host != NULL)
      free(g_chrony_host);

    if ((g_chrony_host = strdup(p_value)) == NULL) {
      ERROR(PLUGIN_NAME ": Error duplicating host name");
      return CHRONY_RC_FAIL;
    }
  } else {
    if (strcasecmp(p_key, CONFIG_KEY_PORT) == 0) {
      if (g_chrony_port != NULL)
        free(g_chrony_port);

      if ((g_chrony_port = strdup(p_value)) == NULL) {
        ERROR(PLUGIN_NAME ": Error duplicating port name");
        return CHRONY_RC_FAIL;
      }
    } else {
      if (strcasecmp(p_key, CONFIG_KEY_TIMEOUT) == 0) {
        time_t tosec = strtol(p_value, NULL, 0);
        g_chrony_timeout = tosec;
      } else if (strcasecmp(p_key, CONFIG_KEY_SOCKET) == 0) {
        sfree(g_chrony_socket_path);
        if ((g_chrony_socket_path = strdup(p_value)) == NULL) {
          ERROR(PLUGIN_NAME ": Error duplicating socket path");
          return CHRONY_RC_FAIL;
        }
      } else if (strcasecmp(p_key, CONFIG_KEY_SERVER_STATS) == 0) {
        g_chrony_server_stats = IS_TRUE(p_value);
      } else if (strcasecmp(p_key, CONFIG_KEY_CLIENTS) == 0) {
        g_chrony_clients = IS_TRUE(p_value);
      } else if (strcasecmp(p_key, CONFIG_KEY_NTP_DATA) == 0) {
        g_chrony_ntp_data = IS_TRUE(p_value);
      } else if (strcasecmp(p_key, CONFIG_KEY_AUTH_DATA) == 0) {
        g_chrony_auth_data = IS_TRUE(p_value);
      } else if (strcasecmp(p_key, CONFIG_KEY_CLIENTS_INTERVAL) == 0) {
        char *end = NULL;
        double interval = strtod(p_value, &end);
        if (end == p_value || *end != '\0' || !(interval >= 0)) {
          ERROR(PLUGIN_NAME ": Invalid " CONFIG_KEY_CLIENTS_INTERVAL ": %s",
                p_value);
          return CHRONY_RC_FAIL;
        }
        g_chrony_clients_interval = DOUBLE_TO_CDTIME_T(interval);
      } else {
        WARNING(PLUGIN_NAME ": Unknown configuration variable: %s %s", p_key,
                p_value);
        return CHRONY_RC_FAIL;
      }
    }
  }
  /* XXX: We could set g_chrony_plugin_instance here to
   * "g_chrony_host-g_chrony_port", but as multiple instances aren't yet
   * supported, we skip this for now */

  return CHRONY_RC_OK;
}

static int chrony_request_daemon_stats(metric_family_t *fams) {
  /* Perform Tracking request */
  int rc;
  size_t chrony_resp_size;
  tChrony_Request chrony_req;
  tChrony_Response chrony_resp;

  chrony_init_req(&chrony_req);
  rc = chrony_query(REQ_TRACKING, &chrony_req, &chrony_resp, &chrony_resp_size);
  if (rc != 0) {
    ERROR(PLUGIN_NAME ": chrony_query (REQ_TRACKING) failed with status %i",
          rc);
    return rc;
  }
#if COLLECT_DEBUG
  {
    char src_addr[IPV6_STR_MAX_SIZE] = {0};
    niptoha(&chrony_resp.body.tracking.addr, src_addr, sizeof(src_addr));
    DEBUG(PLUGIN_NAME
          ": Daemon stat: .addr = %s, .ref_id= %u, .stratum = %u, .leap_status "
          "= %u, .ref_time = %u:%u:%u, .current_correction = %f, .last_offset "
          "= %f, .rms_offset = %f, .freq_ppm = %f, .skew_ppm = %f, .root_delay "
          "= %f, .root_dispersion = %f, .last_update_interval = %f",
          src_addr, ntohs(chrony_resp.body.tracking.f_ref_id),
          ntohs(chrony_resp.body.tracking.f_stratum),
          ntohs(chrony_resp.body.tracking.f_leap_status),
          ntohl(chrony_resp.body.tracking.f_ref_time.tv_sec_high),
          ntohl(chrony_resp.body.tracking.f_ref_time.tv_sec_low),
          ntohl(chrony_resp.body.tracking.f_ref_time.tv_nsec),
          ntohf(chrony_resp.body.tracking.f_current_correction),
          ntohf(chrony_resp.body.tracking.f_last_offset),
          ntohf(chrony_resp.body.tracking.f_rms_offset),
          ntohf(chrony_resp.body.tracking.f_freq_ppm),
          ntohf(chrony_resp.body.tracking.f_skew_ppm),
          ntohf(chrony_resp.body.tracking.f_root_delay),
          ntohf(chrony_resp.body.tracking.f_root_dispersion),
          ntohf(chrony_resp.body.tracking.f_last_update_interval));
  }
#endif

  double time_ref = ntohl(chrony_resp.body.tracking.f_ref_time.tv_nsec);
  time_ref /= 1000000000.0;
  time_ref += ntohl(chrony_resp.body.tracking.f_ref_time.tv_sec_low);
  if (chrony_resp.body.tracking.f_ref_time.tv_sec_high) {
    double secs_high = ntohl(chrony_resp.body.tracking.f_ref_time.tv_sec_high);
    secs_high *= 4294967296.0;
    time_ref += secs_high;
  }

  /* Forward results to collectd-daemon */
  /* source is always 'chrony' to tag daemon-wide data */
  metric_t m = {0};
  metric_label_set(&m, "source", DAEMON_NAME);

  m.value.gauge = ntohs(chrony_resp.body.tracking.f_stratum);
  metric_family_metric_append(&fams[FAM_CHRONY_CLOCK_STRATUM], m);

  m.value.gauge = time_ref; /* unit: s */
  metric_family_metric_append(&fams[FAM_CHRONY_TIME_REF], m);

  m.value.gauge = ntohf(chrony_resp.body.tracking
                            .f_current_correction); /* Offset between system
                                                       time and NTP, unit: s */
  metric_family_metric_append(&fams[FAM_CHRONY_TIME_OFFSET_NTP], m);

  m.value.gauge =
      ntohf(chrony_resp.body.tracking
                .f_last_offset); /* Estimated Offset of the NTP time, unit: s */
  metric_family_metric_append(&fams[FAM_CHRONY_TIME_OFFSET], m);

  m.value.gauge =
      ntohf(chrony_resp.body.tracking
                .f_rms_offset); /* averaged value of the above, unit: s */
  metric_family_metric_append(&fams[FAM_CHRONY_TIME_OFFSET_RMS], m);

  m.value.gauge =
      ntohf(chrony_resp.body.tracking
                .f_freq_ppm); /* Frequency error of the local osc, unit: ppm */
  metric_family_metric_append(&fams[FAM_CHRONY_FREQUENCY_ERROR], m);

  m.value.gauge = ntohf(chrony_resp.body.tracking.f_skew_ppm);
  metric_family_metric_append(&fams[FAM_CHRONY_CLOCK_SKEW], m);

  m.value.gauge = ntohf(chrony_resp.body.tracking
                            .f_root_delay); /* Network latency between local
                                               daemon and the current source */
  metric_family_metric_append(&fams[FAM_CHRONY_ROOT_DELAY], m);

  m.value.gauge = ntohf(chrony_resp.body.tracking.f_root_dispersion);
  metric_family_metric_append(&fams[FAM_CHRONY_ROOT_DISPERSION], m);

  m.value.gauge = ntohf(chrony_resp.body.tracking.f_last_update_interval);
  metric_family_metric_append(&fams[FAM_CHRONY_CLOCK_LAST_UPDATE], m);

  metric_reset(&m);

  metric_family_append(
      &fams[FAM_CHRONY_TRACKING_FREQUENCY_RESIDUAL], NULL, NULL,
      (value_t){.gauge = ntohf(chrony_resp.body.tracking.f_resid_freq_ppm)},
      NULL);

  uint16_t leap_status = ntohs(chrony_resp.body.tracking.f_leap_status);
  for (uint16_t i = 0; chrony_leap_status_name(i) != NULL; i++) {
    metric_family_append(&fams[FAM_CHRONY_TRACKING_LEAP_STATUS],
                         "chrony.leap_status", chrony_leap_status_name(i),
                         (value_t){.gauge = (i == leap_status) ? 1 : 0}, NULL);
  }

  char ref_id[16];
  ssnprintf(ref_id, sizeof(ref_id), "%08" PRIX32,
            (uint32_t)ntohl(chrony_resp.body.tracking.f_ref_id));
  char ref_addr[IPV6_STR_MAX_SIZE] = {0};
  niptoha(&chrony_resp.body.tracking.addr, ref_addr, sizeof(ref_addr));
  metric_label_set(&m, "chrony.reference.id", ref_id);
  metric_family_append(&fams[FAM_CHRONY_TRACKING_REFERENCE],
                       "chrony.reference.address", ref_addr,
                       (value_t){.gauge = 1}, &m);
  metric_reset(&m);

  return CHRONY_RC_OK;
}

static int chrony_request_sources_count(unsigned int *p_count) {
  /* Requests the number of time sources from the chrony daemon */
  int rc;
  size_t chrony_resp_size;
  tChrony_Request chrony_req;
  tChrony_Response chrony_resp;

  DEBUG(PLUGIN_NAME ": Requesting data");
  chrony_init_req(&chrony_req);
  rc =
      chrony_query(REQ_N_SOURCES, &chrony_req, &chrony_resp, &chrony_resp_size);
  if (rc != 0) {
    ERROR(PLUGIN_NAME ": chrony_query (REQ_N_SOURCES) failed with status %i",
          rc);
    return rc;
  }

  *p_count = ntohl(chrony_resp.body.n_sources.f_n_sources);
  DEBUG(PLUGIN_NAME ": Getting data of %d clock sources", *p_count);

  return CHRONY_RC_OK;
}

static int chrony_request_source_data(metric_family_t *fams, int p_src_idx,
                                      char *src_addr, size_t addr_size,
                                      int *p_is_reachable, tChrony_IPAddr *p_ip,
                                      bool *p_is_ntp) {
  /* Perform Source data request for source #p_src_idx */
  int rc;
  size_t chrony_resp_size;
  tChrony_Request chrony_req;
  tChrony_Response chrony_resp;

  chrony_init_req(&chrony_req);
  chrony_req.body.source_data.f_index = htonl(p_src_idx);
  rc = chrony_query(REQ_SOURCE_DATA, &chrony_req, &chrony_resp,
                    &chrony_resp_size);
  if (rc != 0) {
    ERROR(PLUGIN_NAME ": chrony_query (REQ_SOURCE_DATA) failed with status %i",
          rc);
    return rc;
  }

  *p_ip = chrony_resp.body.source_data.addr;
  *p_is_ntp = ntohs(chrony_resp.body.source_data.f_mode) != MODE_REFCLOCK;
  if (!*p_is_ntp)
    nreftostr(chrony_resp.body.source_data.addr.addr.ip4, src_addr, addr_size);
  else
    niptoha(&chrony_resp.body.source_data.addr, src_addr, addr_size);

  DEBUG(PLUGIN_NAME ": Source[%d] data: .addr = %s, .poll = %u, .stratum = %u, "
                    ".state = %u, .mode = %u, .flags = %u, .reach = %u, "
                    ".latest_meas_ago = %u, .orig_latest_meas = %f, "
                    ".latest_meas = %f, .latest_meas_err = %f",
        p_src_idx, src_addr, ntohs(chrony_resp.body.source_data.f_poll),
        ntohs(chrony_resp.body.source_data.f_stratum),
        ntohs(chrony_resp.body.source_data.f_state),
        ntohs(chrony_resp.body.source_data.f_mode),
        ntohs(chrony_resp.body.source_data.f_flags),
        ntohs(chrony_resp.body.source_data.f_reachability),
        ntohl(chrony_resp.body.source_data.f_since_sample),
        ntohf(chrony_resp.body.source_data.f_origin_latest_meas),
        ntohf(chrony_resp.body.source_data.f_latest_meas),
        ntohf(chrony_resp.body.source_data.f_latest_meas_err));

  /* Push NaN if source is currently not reachable */
  int is_reachable = ntohs(chrony_resp.body.source_data.f_reachability) & 0x01;
  *p_is_reachable = is_reachable;

  /* Forward results to collectd-daemon */
  metric_t m = {0};
  metric_label_set(&m, "source", src_addr);

  m.value.gauge =
      is_reachable ? ntohs(chrony_resp.body.source_data.f_stratum) : NAN;
  metric_family_metric_append(&fams[FAM_CHRONY_CLOCK_STRATUM], m);

  m.value.gauge =
      is_reachable ? ntohs(chrony_resp.body.source_data.f_state) : NAN;
  metric_family_metric_append(&fams[FAM_CHRONY_CLOCK_STATE], m);

  m.value.gauge =
      is_reachable ? ntohs(chrony_resp.body.source_data.f_mode) : NAN;
  metric_family_metric_append(&fams[FAM_CHRONY_CLOCK_MODE], m);

  m.value.gauge =
      is_reachable ? ntohs(chrony_resp.body.source_data.f_reachability) : NAN;
  metric_family_metric_append(&fams[FAM_CHRONY_CLOCK_REACHABILITY], m);

  m.value.gauge =
      is_reachable ? ntohl(chrony_resp.body.source_data.f_since_sample) : NAN;
  metric_family_metric_append(&fams[FAM_CHRONY_CLOCK_LAST_MEAS], m);

  m.value.gauge = is_reachable
                      ? ntohf(chrony_resp.body.source_data.f_origin_latest_meas)
                      : NAN;
  metric_family_metric_append(&fams[FAM_CHRONY_TIME_OFFSET], m);

  metric_reset(&m);

  if (is_reachable) {
    metric_t src = {0};
    char const *label = "chrony.source.address";
    int16_t poll = (int16_t)ntohs(chrony_resp.body.source_data.f_poll);
    metric_family_append(&fams[FAM_CHRONY_SOURCE_POLL_INTERVAL], label,
                         src_addr, (value_t){.gauge = pow(2.0, poll)}, &src);
    metric_family_append(
        &fams[FAM_CHRONY_SOURCE_LAST_SAMPLE_OFFSET], label, src_addr,
        (value_t){.gauge = ntohf(chrony_resp.body.source_data.f_latest_meas)},
        &src);
    metric_family_append(
        &fams[FAM_CHRONY_SOURCE_LAST_SAMPLE_ERROR], label, src_addr,
        (value_t){.gauge =
                      ntohf(chrony_resp.body.source_data.f_latest_meas_err)},
        &src);
  }

  return CHRONY_RC_OK;
}

static int chrony_request_source_stats(metric_family_t *fams, int p_src_idx,
                                       const char *src_addr,
                                       const int *p_is_reachable) {
  /* Perform Source stats request for source #p_src_idx */
  int rc;
  size_t chrony_resp_size;
  tChrony_Request chrony_req;
  tChrony_Response chrony_resp;
  double skew_ppm, frequency_error;

  if (*p_is_reachable == 0) {
    skew_ppm = 0;
    frequency_error = 0;
  } else {
    chrony_init_req(&chrony_req);
    chrony_req.body.source_stats.f_index = htonl(p_src_idx);
    rc = chrony_query(REQ_SOURCE_STATS, &chrony_req, &chrony_resp,
                      &chrony_resp_size);
    if (rc != 0) {
      ERROR(PLUGIN_NAME
            ": chrony_query (REQ_SOURCE_STATS) failed with status %i",
            rc);
      return rc;
    }

    skew_ppm = ntohf(chrony_resp.body.source_stats.f_skew_ppm);
    frequency_error = ntohf(chrony_resp.body.source_stats.f_rtc_gain_rate_ppm);

    /* f_rtc_seconds_fast is the standard deviation ("sd" in
     * RPY_Sourcestats of chrony/candm.h). */
    metric_t src = {0};
    char const *label = "chrony.source.address";
    metric_family_append(
        &fams[FAM_CHRONY_SOURCE_SAMPLES], label, src_addr,
        (value_t){.up_down = ntohl(chrony_resp.body.source_stats.f_n_samples)},
        &src);
    metric_family_append(
        &fams[FAM_CHRONY_SOURCE_RUNS], label, src_addr,
        (value_t){.up_down = ntohl(chrony_resp.body.source_stats.f_n_runs)},
        &src);
    metric_family_append(
        &fams[FAM_CHRONY_SOURCE_SAMPLES_SPAN], label, src_addr,
        (value_t){.gauge = ntohl(chrony_resp.body.source_stats.f_span_seconds)},
        &src);
    metric_family_append(
        &fams[FAM_CHRONY_SOURCE_STDDEV], label, src_addr,
        (value_t){.gauge =
                      ntohf(chrony_resp.body.source_stats.f_rtc_seconds_fast)},
        &src);
    metric_family_append(
        &fams[FAM_CHRONY_SOURCE_OFFSET_ESTIMATED], label, src_addr,
        (value_t){.gauge = ntohf(chrony_resp.body.source_stats.f_est_offset)},
        &src);

    DEBUG(PLUGIN_NAME
          ": Source[%d] stat: .addr = %s, .ref_id= %u, .n_samples = %u, "
          ".n_runs = %u, .span_seconds = %u, .rtc_seconds_fast = %f, "
          ".rtc_gain_rate_ppm = %f, .skew_ppm= %f, .est_offset = %f, "
          ".est_offset_err = %f",
          p_src_idx, src_addr, ntohl(chrony_resp.body.source_stats.f_ref_id),
          ntohl(chrony_resp.body.source_stats.f_n_samples),
          ntohl(chrony_resp.body.source_stats.f_n_runs),
          ntohl(chrony_resp.body.source_stats.f_span_seconds),
          ntohf(chrony_resp.body.source_stats.f_rtc_seconds_fast),
          frequency_error, skew_ppm,
          ntohf(chrony_resp.body.source_stats.f_est_offset),
          ntohf(chrony_resp.body.source_stats.f_est_offset_err));

  } /* if (*is_reachable) */

  /* Forward results to collectd-daemon */

  metric_t m = {0};
  metric_label_set(&m, "source", src_addr);

  m.value.gauge = *p_is_reachable ? skew_ppm : NAN;
  metric_family_metric_append(&fams[FAM_CHRONY_CLOCK_SKEW], m);

  m.value.gauge = *p_is_reachable ? frequency_error : NAN; /* unit: ppm */
  metric_family_metric_append(&fams[FAM_CHRONY_FREQUENCY_ERROR], m);

  metric_reset(&m);

  return CHRONY_RC_OK;
}

/* chrony_check_status checks the status of a reply to a command that chronyd
 * may answer only on its unix socket. */
static int chrony_check_status(char const *name, uint16_t status,
                               c_complain_t *complaint) {
  if (status == STT_SUCCESS) {
    c_release(LOG_INFO, complaint, PLUGIN_NAME ": %s: chronyd answers again.",
              name);
    return CHRONY_RC_OK;
  }
  if (status == STT_UNAUTH) {
    c_complain(LOG_ERR, complaint,
               PLUGIN_NAME ": %s: chronyd does not allow this request. Use "
                           "the \"" CONFIG_KEY_SOCKET "\" option.",
               name);
  } else if (status == STT_INACTIVE) {
    c_complain(LOG_ERR, complaint,
               PLUGIN_NAME ": %s: The feature is not active in chronyd.", name);
  } else {
    c_complain(LOG_ERR, complaint,
               PLUGIN_NAME ": %s: chronyd returned status %u.", name, status);
  }
  return CHRONY_RC_FAIL;
}

static int chrony_request_server_stats(metric_family_t *fams) {
  uint8_t data[CHRONY_MAX_REPLY_DATA];
  size_t len = 0;
  uint16_t reply = 0, status = 0;
  int rc =
      chrony_query_raw(REQ_SERVER_STATS, NULL, 0, &reply, &status, data, &len);
  if (rc != CHRONY_RC_OK)
    return rc;
  rc = chrony_check_status("serverstats", status,
                           &g_chrony_server_stats_complaint);
  if (rc != CHRONY_RC_OK)
    return rc;

  chrony_server_stats_t s = {0};
  rc = chrony_parse_server_stats(reply, data, len, &s);
  if (rc != CHRONY_RC_OK)
    return rc;

  metric_t m = {0};
  metric_family_t *fam = &fams[FAM_CHRONY_SERVER_NTP_REQUESTS];
  char const *state = "chrony.request.state";
  metric_family_append(fam, state, "received", (value_t){.counter = s.ntp_hits},
                       &m);
  metric_family_append(fam, state, "dropped", (value_t){.counter = s.ntp_drops},
                       &m);
  if (s.version >= 2)
    metric_family_append(fam, state, "authenticated",
                         (value_t){.counter = s.ntp_auth_hits}, &m);
  if (s.version >= 3)
    metric_family_append(fam, state, "interleaved",
                         (value_t){.counter = s.ntp_interleaved_hits}, &m);

  fam = &fams[FAM_CHRONY_SERVER_COMMAND_REQUESTS];
  metric_family_append(fam, state, "received", (value_t){.counter = s.cmd_hits},
                       &m);
  metric_family_append(fam, state, "dropped", (value_t){.counter = s.cmd_drops},
                       &m);

  if (s.version >= 2) {
    fam = &fams[FAM_CHRONY_SERVER_NTS_KE_CONNECTIONS];
    char const *cstate = "chrony.connection.state";
    metric_family_append(fam, cstate, "accepted",
                         (value_t){.counter = s.nke_hits}, &m);
    metric_family_append(fam, cstate, "dropped",
                         (value_t){.counter = s.nke_drops}, &m);
  }

  metric_family_append(&fams[FAM_CHRONY_SERVER_CLIENT_LOG_DROPPED], NULL, NULL,
                       (value_t){.counter = s.log_drops}, &m);

  if (s.version >= 3) {
    metric_family_append(&fams[FAM_CHRONY_SERVER_TIMESTAMPS_HELD], NULL, NULL,
                         (value_t){.up_down = (int64_t)s.ntp_timestamps}, &m);
    metric_family_append(&fams[FAM_CHRONY_SERVER_TIMESTAMPS_SPAN], NULL, NULL,
                         (value_t){.gauge = (gauge_t)s.ntp_span_seconds}, &m);
  }

  if (s.version >= 4) {
    struct {
      char const *source;
      char const *direction;
      uint64_t value;
    } timestamps[] = {
        {"daemon", "receive", s.ntp_daemon_rx_timestamps},
        {"daemon", "transmit", s.ntp_daemon_tx_timestamps},
        {"kernel", "receive", s.ntp_kernel_rx_timestamps},
        {"kernel", "transmit", s.ntp_kernel_tx_timestamps},
        {"hardware", "receive", s.ntp_hw_rx_timestamps},
        {"hardware", "transmit", s.ntp_hw_tx_timestamps},
    };
    fam = &fams[FAM_CHRONY_SERVER_RESPONSES_TIMESTAMPED];
    for (size_t i = 0; i < STATIC_ARRAY_SIZE(timestamps); i++) {
      metric_label_set(&m, "chrony.timestamp.source", timestamps[i].source);
      metric_family_append(fam, "network.io.direction", timestamps[i].direction,
                           (value_t){.counter = timestamps[i].value}, &m);
    }
  }

  metric_reset(&m);
  return CHRONY_RC_OK;
}

static void chrony_append_distribution(metric_family_t *fam,
                                       chrony_distribution_t const *d,
                                       double const *bounds, size_t bounds_num,
                                       metric_t const *templ) {
  for (size_t i = 0; i < bounds_num; i++) {
    char le[32];
    ssnprintf(le, sizeof(le), "%g", bounds[i]);
    metric_family_append(fam, "le", le,
                         (value_t){.up_down = (int64_t)d->buckets[i]}, templ);
  }
  metric_family_append(fam, "le", "+Inf",
                       (value_t){.up_down = (int64_t)d->total}, templ);
}

/* chrony_request_clients reads the full client log of chronyd and appends
 * aggregates. chronyd returns at most CHRONY_MAX_CLIENT_ACCESSES clients for
 * each request. */
static int chrony_request_clients(metric_family_t *fams) {
  chrony_clients_stats_t stats = {0};
  uint32_t first_index = 0;

  while (true) {
    /* REQ_ClientAccessesByIndex: first_index, n_clients, min_hits, reset,
     * EOR. */
    uint8_t req[5 * sizeof(uint32_t)] = {0};
    chrony_put_u32(req, first_index);
    chrony_put_u32(req + 4, CHRONY_MAX_CLIENT_ACCESSES);

    uint8_t data[CHRONY_MAX_REPLY_DATA];
    size_t len = 0;
    uint16_t reply = 0, status = 0;
    int rc = chrony_query_raw(REQ_CLIENT_ACCESSES_BY_INDEX3, req, sizeof(req),
                              &reply, &status, data, &len);
    if (rc != CHRONY_RC_OK)
      return rc;
    rc = chrony_check_status("clients", status, &g_chrony_clients_complaint);
    if (rc != CHRONY_RC_OK)
      return rc;
    if (reply != RPY_CLIENT_ACCESSES_BY_INDEX3) {
      ERROR(PLUGIN_NAME ": Unexpected clients reply %u", reply);
      return CHRONY_RC_FAIL;
    }

    uint32_t n_indices = 0, next_index = 0;
    chrony_client_t clients[CHRONY_MAX_CLIENT_ACCESSES];
    size_t clients_num = 0;
    rc = chrony_parse_clients(data, len, &n_indices, &next_index, clients,
                              &clients_num);
    if (rc != CHRONY_RC_OK)
      return rc;

    for (size_t i = 0; i < clients_num; i++)
      chrony_clients_add(&stats, &clients[i]);

    if (chrony_clients_done(first_index, next_index, n_indices))
      break;
    first_index = next_index;
  }

  metric_t m = {.interval = g_chrony_clients_interval};
  metric_family_append(&fams[FAM_CHRONY_SERVER_CLIENTS],
                       "chrony.client.protocol", "ntp",
                       (value_t){.up_down = (int64_t)stats.ntp_clients}, &m);
  metric_family_append(&fams[FAM_CHRONY_SERVER_CLIENTS],
                       "chrony.client.protocol", "nts",
                       (value_t){.up_down = (int64_t)stats.nts_clients}, &m);
  chrony_append_distribution(&fams[FAM_CHRONY_SERVER_CLIENTS_LAST_REQUEST],
                             &stats.last_request, chrony_time_buckets,
                             STATIC_ARRAY_SIZE(chrony_time_buckets), &m);
  chrony_append_distribution(&fams[FAM_CHRONY_SERVER_CLIENTS_INTERVAL],
                             &stats.interval, chrony_time_buckets,
                             STATIC_ARRAY_SIZE(chrony_time_buckets), &m);
  chrony_append_distribution(&fams[FAM_CHRONY_SERVER_CLIENTS_DROPS],
                             &stats.drops, chrony_drop_buckets,
                             STATIC_ARRAY_SIZE(chrony_drop_buckets), &m);
  return CHRONY_RC_OK;
}

/* chrony_query_source sends a request with the IP address of an NTP source
 * (REQ_NTPData and REQ_AuthData in chrony/candm.h). It returns
 * CHRONY_RC_OK and sets "*found" to false when chronyd does not know the
 * source. */
static int chrony_query_source(uint16_t command, char const *name,
                               tChrony_IPAddr const *ip,
                               c_complain_t *complaint, uint16_t *reply,
                               uint8_t *data, size_t *len, bool *found) {
  uint8_t req[sizeof(*ip) + sizeof(int32_t)] = {0};
  memcpy(req, ip, sizeof(*ip));

  uint16_t status = 0;
  int rc =
      chrony_query_raw(command, req, sizeof(req), reply, &status, data, len);
  if (rc != CHRONY_RC_OK)
    return rc;
  *found = (status != STT_NOSUCHSOURCE);
  if (!*found)
    return CHRONY_RC_OK;
  return chrony_check_status(name, status, complaint);
}

static int chrony_request_ntp_data(metric_family_t *fams,
                                   tChrony_IPAddr const *ip,
                                   char const *src_addr) {
  uint8_t data[CHRONY_MAX_REPLY_DATA];
  size_t len = 0;
  uint16_t reply = 0;
  bool found = false;
  int rc = chrony_query_source(REQ_NTP_DATA, "ntpdata", ip,
                               &g_chrony_ntp_data_complaint, &reply, data, &len,
                               &found);
  if (rc != CHRONY_RC_OK || !found)
    return rc;
  if (reply != RPY_NTP_DATA && reply != RPY_NTP_DATA2) {
    ERROR(PLUGIN_NAME ": Unexpected NTP data reply %u", reply);
    return CHRONY_RC_FAIL;
  }

  chrony_ntp_data_t d = {0};
  rc = chrony_parse_ntp_data(data, len, &d);
  if (rc != CHRONY_RC_OK)
    return rc;

  struct {
    size_t fam;
    double value;
  } values[] = {
      {FAM_CHRONY_SOURCE_NTP_PEER_OFFSET, d.offset},
      {FAM_CHRONY_SOURCE_NTP_PEER_DELAY, d.peer_delay},
      {FAM_CHRONY_SOURCE_NTP_PEER_DISPERSION, d.peer_dispersion},
      {FAM_CHRONY_SOURCE_NTP_RESPONSE_TIME, d.response_time},
      {FAM_CHRONY_SOURCE_NTP_JITTER_ASYMMETRY, d.jitter_asymmetry},
  };
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(values); i++) {
    metric_family_append(&fams[values[i].fam], "chrony.source.address",
                         src_addr, (value_t){.gauge = values[i].value}, NULL);
  }
  return CHRONY_RC_OK;
}

static int chrony_request_auth_data(metric_family_t *fams,
                                    tChrony_IPAddr const *ip,
                                    char const *src_addr) {
  uint8_t data[CHRONY_MAX_REPLY_DATA];
  size_t len = 0;
  uint16_t reply = 0;
  bool found = false;
  int rc = chrony_query_source(REQ_AUTH_DATA, "authdata", ip,
                               &g_chrony_auth_data_complaint, &reply, data,
                               &len, &found);
  if (rc != CHRONY_RC_OK || !found)
    return rc;
  if (reply != RPY_AUTH_DATA) {
    ERROR(PLUGIN_NAME ": Unexpected authentication data reply %u", reply);
    return CHRONY_RC_FAIL;
  }

  chrony_auth_data_t d = {0};
  rc = chrony_parse_auth_data(data, len, &d);
  if (rc != CHRONY_RC_OK)
    return rc;

  char key_id[16], key_type[16];
  ssnprintf(key_id, sizeof(key_id), "%" PRIu32, d.key_id);
  ssnprintf(key_type, sizeof(key_type), "%" PRIu16, d.key_type);

  metric_t m = {0};
  metric_label_set(&m, "chrony.source.address", src_addr);
  metric_label_set(&m, "chrony.auth.key_id", key_id);
  metric_label_set(&m, "chrony.auth.key_type", key_type);
  metric_family_append(&fams[FAM_CHRONY_SOURCE_AUTH_INFO], "chrony.auth.mode",
                       chrony_auth_mode_name(d.mode), (value_t){.gauge = 1},
                       &m);
  metric_reset(&m);

  struct {
    size_t fam;
    double value;
  } values[] = {
      {FAM_CHRONY_SOURCE_AUTH_KEY_LENGTH, d.key_length},
      {FAM_CHRONY_SOURCE_AUTH_KE_ATTEMPTS, d.ke_attempts},
      {FAM_CHRONY_SOURCE_AUTH_COOKIES, d.cookies},
      {FAM_CHRONY_SOURCE_AUTH_COOKIE_LENGTH, d.cookie_length},
      {FAM_CHRONY_SOURCE_AUTH_NAK, d.nak},
  };
  for (size_t i = 0; i < STATIC_ARRAY_SIZE(values); i++) {
    metric_family_append(&fams[values[i].fam], "chrony.source.address",
                         src_addr, (value_t){.gauge = values[i].value}, NULL);
  }
  /* UINT32_MAX means that no NTS-KE was successful. */
  if (d.last_ke_ago != UINT32_MAX)
    metric_family_append(&fams[FAM_CHRONY_SOURCE_AUTH_LAST_KE_AGE],
                         "chrony.source.address", src_addr,
                         (value_t){.gauge = d.last_ke_ago}, NULL);
  return CHRONY_RC_OK;
}

/* chrony_clients_due returns true when the client log must be read now. */
static bool chrony_clients_due(cdtime_t now) {
  if (g_chrony_clients_interval == 0 || g_chrony_clients_last == 0)
    return true;
  /* Allow half a read interval of jitter. */
  return now - g_chrony_clients_last + plugin_get_interval() / 2 >=
         g_chrony_clients_interval;
}

static int chrony_read(void) {
  /* collectd read callback: Perform data acquisition */
  int rc;
  unsigned int n_sources;
  metric_family_t fams[FAM_CHRONY_MAX] = {
      [FAM_CHRONY_CLOCK_MODE] =
          {
              .name = "chrony_clock_mode",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_CLOCK_LAST_MEAS] =
          {
              .name = "chrony_clock_last_measurement_seconds",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_CLOCK_LAST_UPDATE] =
          {
              .name = "chrony_clock_last_update_seconds",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_CLOCK_REACHABILITY] =
          {
              .name = "chrony_clock_reachability",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_CLOCK_SKEW] =
          {
              .name = "chrony_clock_skew_ppm",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_CLOCK_STATE] =
          {
              .name = "chrony_clock_state",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_CLOCK_STRATUM] =
          {
              .name = "chrony_clock_stratum",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_FREQUENCY_ERROR] =
          {
              .name = "chrony_frequency_error_ppm",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_ROOT_DELAY] =
          {
              .name = "chrony_root_delay_seconds",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_ROOT_DISPERSION] =
          {
              .name = "chrony_root_dispersion_seconds",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_TIME_OFFSET_NTP] =
          {
              .name = "chrony_time_offset_ntp_seconds",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_TIME_OFFSET_RMS] =
          {
              .name = "chrony_time_offset_rms_seconds",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_TIME_OFFSET] =
          {
              .name = "chrony_time_offset_seconds",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_TIME_REF] =
          {
              .name = "chrony_time_ref_seconds",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SERVER_NTP_REQUESTS] =
          {
              .name = "chrony.server.ntp.requests",
              .help = "NTP requests received by chronyd",
              .unit = "{request}",
              .type = METRIC_TYPE_COUNTER,
          },
      [FAM_CHRONY_SERVER_COMMAND_REQUESTS] =
          {
              .name = "chrony.server.command.requests",
              .help = "Command requests received by chronyd",
              .unit = "{request}",
              .type = METRIC_TYPE_COUNTER,
          },
      [FAM_CHRONY_SERVER_NTS_KE_CONNECTIONS] =
          {
              .name = "chrony.server.nts_ke.connections",
              .help = "NTS-KE connections received by chronyd",
              .unit = "{connection}",
              .type = METRIC_TYPE_COUNTER,
          },
      [FAM_CHRONY_SERVER_CLIENT_LOG_DROPPED] =
          {
              .name = "chrony.server.client_log.dropped",
              .help = "Client log records that chronyd dropped to limit its "
                      "memory use",
              .unit = "{record}",
              .type = METRIC_TYPE_COUNTER,
          },
      [FAM_CHRONY_SERVER_TIMESTAMPS_HELD] =
          {
              .name = "chrony.server.ntp.timestamps.held",
              .help = "Pairs of receive and transmit timestamps that chronyd "
                      "holds for clients in the interleaved mode",
              .unit = "{timestamp}",
              .type = METRIC_TYPE_UP_DOWN,
          },
      [FAM_CHRONY_SERVER_TIMESTAMPS_SPAN] =
          {
              .name = "chrony.server.ntp.timestamps.span",
              .help = "Interval covered by the held NTP timestamps",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SERVER_RESPONSES_TIMESTAMPED] =
          {
              .name = "chrony.server.ntp.responses.timestamped",
              .help = "NTP responses that include a timestamp captured by the "
                      "daemon, the kernel or the hardware",
              .unit = "{response}",
              .type = METRIC_TYPE_COUNTER,
          },
      [FAM_CHRONY_SERVER_CLIENTS] =
          {
              .name = "chrony.server.clients",
              .help = "Clients in the client log of chronyd. NTS clients "
                      "completed an NTS-KE handshake.",
              .unit = "{client}",
              .type = METRIC_TYPE_UP_DOWN,
          },
      [FAM_CHRONY_SERVER_CLIENTS_LAST_REQUEST] =
          {
              .name = "chrony.server.clients.ntp.last_request",
              .help = "Clients by the time since their last NTP request in "
                      "seconds (cumulative buckets)",
              .unit = "{client}",
              .type = METRIC_TYPE_UP_DOWN,
          },
      [FAM_CHRONY_SERVER_CLIENTS_INTERVAL] =
          {
              .name = "chrony.server.clients.ntp.interval",
              .help = "Clients by the mean interval between their NTP "
                      "requests in seconds (cumulative buckets)",
              .unit = "{client}",
              .type = METRIC_TYPE_UP_DOWN,
          },
      [FAM_CHRONY_SERVER_CLIENTS_DROPS] =
          {
              .name = "chrony.server.clients.ntp.drops",
              .help = "Clients by the number of their dropped NTP requests "
                      "(cumulative buckets)",
              .unit = "{client}",
              .type = METRIC_TYPE_UP_DOWN,
          },
      [FAM_CHRONY_TRACKING_FREQUENCY_RESIDUAL] =
          {
              .name = "chrony.tracking.frequency.residual",
              .help = "Difference between the frequency of the reference "
                      "source and the frequency in use",
              .unit = "[ppm]",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_TRACKING_LEAP_STATUS] =
          {
              .name = "chrony.tracking.leap_status",
              .help = "Leap status of chronyd, 1 for the current status",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_TRACKING_REFERENCE] =
          {
              .name = "chrony.tracking.reference",
              .help =
                  "Reference ID and address of the reference source, always 1",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_POLL_INTERVAL] =
          {
              .name = "chrony.source.poll_interval",
              .help = "Polling interval of the source",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_LAST_SAMPLE_OFFSET] =
          {
              .name = "chrony.source.last_sample.offset",
              .help = "Offset of the last sample of the source, adjusted for "
                      "later corrections",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_LAST_SAMPLE_ERROR] =
          {
              .name = "chrony.source.last_sample.error",
              .help = "Error margin of the last sample of the source",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_SAMPLES] =
          {
              .name = "chrony.source.samples",
              .help = "Samples of the source that chronyd keeps",
              .unit = "{sample}",
              .type = METRIC_TYPE_UP_DOWN,
          },
      [FAM_CHRONY_SOURCE_RUNS] =
          {
              .name = "chrony.source.runs",
              .help = "Runs of residuals with the same sign after the last "
                      "regression",
              .unit = "{run}",
              .type = METRIC_TYPE_UP_DOWN,
          },
      [FAM_CHRONY_SOURCE_SAMPLES_SPAN] =
          {
              .name = "chrony.source.samples.span",
              .help = "Interval between the oldest and the newest sample of "
                      "the source",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_STDDEV] =
          {
              .name = "chrony.source.stddev",
              .help =
                  "Estimated standard deviation of the samples of the source",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_OFFSET_ESTIMATED] =
          {
              .name = "chrony.source.offset.estimated",
              .help = "Estimated offset of the source",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_NTP_PEER_OFFSET] =
          {
              .name = "chrony.source.ntp.peer.offset",
              .help = "Offset of the last NTP measurement of the source",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_NTP_PEER_DELAY] =
          {
              .name = "chrony.source.ntp.peer.delay",
              .help =
                  "Round-trip delay of the last NTP measurement of the source",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_NTP_PEER_DISPERSION] =
          {
              .name = "chrony.source.ntp.peer.dispersion",
              .help = "Dispersion of the last NTP measurement of the source",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_NTP_RESPONSE_TIME] =
          {
              .name = "chrony.source.ntp.response_time",
              .help =
                  "Time that the source used to process the last NTP request",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_NTP_JITTER_ASYMMETRY] =
          {
              .name = "chrony.source.ntp.jitter_asymmetry",
              .help = "Estimated asymmetry of the network jitter on the path "
                      "to the source",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_AUTH_INFO] =
          {
              .name = "chrony.source.auth.info",
              .help = "Authentication mode and key of the source, always 1",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_AUTH_KEY_LENGTH] =
          {
              .name = "chrony.source.auth.key_length",
              .help = "Length of the authentication key of the source",
              .unit = "bit",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_AUTH_KE_ATTEMPTS] =
          {
              .name = "chrony.source.auth.ke_attempts",
              .help = "NTS-KE attempts since the last successful key exchange",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_AUTH_LAST_KE_AGE] =
          {
              .name = "chrony.source.auth.last_ke_age",
              .help = "Time since the last successful NTS-KE",
              .unit = "s",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_AUTH_COOKIES] =
          {
              .name = "chrony.source.auth.cookies",
              .help = "NTS cookies that chronyd holds for the source",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_AUTH_COOKIE_LENGTH] =
          {
              .name = "chrony.source.auth.cookie_length",
              .help = "Length of the next NTS cookie",
              .unit = "By",
              .type = METRIC_TYPE_GAUGE,
          },
      [FAM_CHRONY_SOURCE_AUTH_NAK] =
          {
              .name = "chrony.source.auth.nak",
              .help = "1 if the last NTS response was a NAK",
              .unit = "1",
              .type = METRIC_TYPE_GAUGE,
          },
  };

  if (g_chrony_seq_is_initialized == 0) {
    /* Seed RNG for sequence number generation */
    rc = chrony_init_seq();
    if (rc != CHRONY_RC_OK)
      return rc;

    g_chrony_seq_is_initialized = 1;
  }

  /* Ignore late responses that may have been received */
  chrony_flush_recv_queue();

  /* Get daemon stats */
  rc = chrony_request_daemon_stats(fams);
  if (rc != CHRONY_RC_OK)
    return rc;

  /* Get number of time sources, then check every source for status */
  rc = chrony_request_sources_count(&n_sources);
  if (rc != CHRONY_RC_OK)
    return rc;

  for (unsigned int now_src = 0; now_src < n_sources; ++now_src) {
    char src_addr[IPV6_STR_MAX_SIZE] = {0};
    int is_reachable;
    tChrony_IPAddr ip = {0};
    bool is_ntp = false;
    rc = chrony_request_source_data(fams, now_src, src_addr, sizeof(src_addr),
                                    &is_reachable, &ip, &is_ntp);
    if (rc != CHRONY_RC_OK)
      return rc;

    rc = chrony_request_source_stats(fams, now_src, src_addr, &is_reachable);
    if (rc != CHRONY_RC_OK)
      return rc;

    /* Reference clocks have no NTP and authentication data. An error does
     * not stop the dispatch of the other values. */
    if (is_ntp && g_chrony_ntp_data)
      chrony_request_ntp_data(fams, &ip, src_addr);
    if (is_ntp && g_chrony_auth_data)
      chrony_request_auth_data(fams, &ip, src_addr);
  }

  /* An error in the server statistics or the client log does not stop the
   * dispatch of the other values. */
  if (g_chrony_server_stats)
    chrony_request_server_stats(fams);

  cdtime_t now = cdtime();
  if (g_chrony_clients && chrony_clients_due(now) &&
      chrony_request_clients(fams) == CHRONY_RC_OK)
    g_chrony_clients_last = now;

  for (size_t i = 0; i < FAM_CHRONY_MAX; i++) {
    int status = plugin_dispatch_metric_family(&fams[i]);
    if (status != 0) {
      ERROR("chrony plugin: plugin_dispatch_metric_family failed: %s",
            STRERROR(status));
    }
    metric_family_metric_reset(&fams[i]);
  }

  return CHRONY_RC_OK;
}

static int chrony_init(void) {
  if (g_chrony_socket_path != NULL &&
      (g_chrony_host != NULL || g_chrony_port != NULL)) {
    ERROR(PLUGIN_NAME ": The options \"" CONFIG_KEY_SOCKET
                      "\" and \"" CONFIG_KEY_HOST "\"/\"" CONFIG_KEY_PORT
                      "\" cannot be used together.");
    return CHRONY_RC_FAIL;
  }
  return CHRONY_RC_OK;
}

static int chrony_shutdown(void) {
  /* Collectd shutdown callback: Free mem */
  chrony_disconnect();
  sfree(g_chrony_socket_path);
  if (g_chrony_host != NULL)
    sfree(g_chrony_host);

  if (g_chrony_port != NULL)
    sfree(g_chrony_port);

  if (g_chrony_plugin_instance != NULL)
    sfree(g_chrony_plugin_instance);

  return CHRONY_RC_OK;
}

void module_register(void) {
  plugin_register_config(PLUGIN_NAME_SHORT, chrony_config, g_config_keys,
                         g_config_keys_num);
  plugin_register_init(PLUGIN_NAME_SHORT, chrony_init);
  plugin_register_read(PLUGIN_NAME_SHORT, chrony_read);
  plugin_register_shutdown(PLUGIN_NAME_SHORT, chrony_shutdown);
}
