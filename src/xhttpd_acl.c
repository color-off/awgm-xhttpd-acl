#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#ifndef RTLD_NEXT
#define RTLD_NEXT ((void *) -1l)
#endif

#define ACL_LIB_PATH  "/opt/lib/xhttpd_acl.so"
#define CONFIG_PATH   "/opt/etc/xhttpd_acl.conf"
#define LOG_PATH      "/tmp/xhttpd_acl.log"
#define MAX_LOG_BYTES 262144
#define MAX_RULES     256
#define MAX_PROTECTS  32

#define PROTO_ANY 0
#define PROTO_TCP 1
#define PROTO_UDP 2

struct cidr_net {
    uint32_t net;
    uint32_t mask;
};

struct acl_rule {
    uint32_t net;
    uint32_t mask;
    uint16_t port_min;
    uint16_t port_max;
    uint8_t  proto;
    uint8_t  allow; /* 1 = ALLOW, 0 = DENY */
};

struct acl_config {
    struct cidr_net protects[MAX_PROTECTS];
    int             protect_count;
    struct acl_rule rules[MAX_RULES];
    int             rule_count;
    int             block_ipv6_local;
    int             log_level;
};

static int     (*real_connect)(int, const struct sockaddr *, socklen_t) = NULL;
static ssize_t (*real_sendto)(int, const void *, size_t, int, const struct sockaddr *, socklen_t) = NULL;
static ssize_t (*real_sendmsg)(int, const struct msghdr *, int) = NULL;

static pthread_once_t    g_init_once = PTHREAD_ONCE_INIT;
static pthread_mutex_t   g_log_lock  = PTHREAD_MUTEX_INITIALIZER;
static struct acl_config g_cfg;

/* Fail-closed fallback: full 1:1 IPv4 parity with allow_private=0 in sniff_and_dial.c */
static void init_default_failclosed(struct acl_config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->protects[0].net  = 0x00000000U; cfg->protects[0].mask  = 0xFF000000U; /* 0.0.0.0/8 */
    cfg->protects[1].net  = 0x0A000000U; cfg->protects[1].mask  = 0xFF000000U; /* 10.0.0.0/8 */
    cfg->protects[2].net  = 0x64400000U; cfg->protects[2].mask  = 0xFFC00000U; /* 100.64.0.0/10 */
    cfg->protects[3].net  = 0x7F000000U; cfg->protects[3].mask  = 0xFF000000U; /* 127.0.0.0/8 */
    cfg->protects[4].net  = 0xA9FE0000U; cfg->protects[4].mask  = 0xFFFF0000U; /* 169.254.0.0/16 */
    cfg->protects[5].net  = 0xAC100000U; cfg->protects[5].mask  = 0xFFF00000U; /* 172.16.0.0/12 */
    cfg->protects[6].net  = 0xC0000000U; cfg->protects[6].mask  = 0xFFFFFF00U; /* 192.0.0.0/24 */
    cfg->protects[7].net  = 0xC0000200U; cfg->protects[7].mask  = 0xFFFFFF00U; /* 192.0.2.0/24 */
    cfg->protects[8].net  = 0xC0A80000U; cfg->protects[8].mask  = 0xFFFF0000U; /* 192.168.0.0/16 */
    cfg->protects[9].net  = 0xC6336400U; cfg->protects[9].mask  = 0xFFFFFF00U; /* 198.51.100.0/24 */
    cfg->protects[10].net = 0xCB007100U; cfg->protects[10].mask = 0xFFFFFF00U; /* 203.0.113.0/24 */
    cfg->protects[11].net = 0xE0000000U; cfg->protects[11].mask = 0xF0000000U; /* 224.0.0.0/4 */
    cfg->protects[12].net = 0xF0000000U; cfg->protects[12].mask = 0xF0000000U; /* 240.0.0.0/4 */
    cfg->protect_count    = 13;
    cfg->block_ipv6_local = 1;
    cfg->log_level        = 0;
}

static char *trim_ws(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) s[--len] = '\0';
    return s;
}

static int parse_cidr(const char *str, uint32_t *out_net, uint32_t *out_mask) {
    char buf[64];
    int n = snprintf(buf, sizeof(buf), "%s", str);
    if (n < 0 || (size_t)n >= sizeof(buf)) return 0;

    int prefix = 32;
    char *slash = strchr(buf, '/');
    if (slash) {
        *slash = '\0';
        char *end = NULL;
        long v = strtol(slash + 1, &end, 10);
        if (end == slash + 1 || *end != '\0' || v < 0 || v > 32) return 0;
        prefix = (int)v;
    }

    struct in_addr in;
    if (inet_pton(AF_INET, buf, &in) != 1) return 0;

    uint32_t ip = ntohl(in.s_addr);
    uint32_t mask = (prefix == 0) ? 0U : (~0U << (32 - prefix));
    *out_net  = ip & mask;
    *out_mask = mask;
    return 1;
}

static int parse_ports(const char *str, uint16_t *pmin, uint16_t *pmax) {
    if (!str || *str == '\0' || strcmp(str, "*") == 0) {
        *pmin = 0;
        *pmax = 65535;
        return 1;
    }
    char *dash = strchr(str, '-');
    char *end = NULL;
    if (dash) {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "%s", str);
        if (n < 0 || (size_t)n >= sizeof(buf)) return 0;
        char *d = strchr(buf, '-');
        *d = '\0';
        long a = strtol(buf, &end, 10);
        if (end == buf || *end != '\0' || a < 0 || a > 65535) return 0;
        long b = strtol(d + 1, &end, 10);
        if (end == d + 1 || *end != '\0' || b < 0 || b > 65535 || a > b) return 0;
        *pmin = (uint16_t)a;
        *pmax = (uint16_t)b;
        return 1;
    }
    long p = strtol(str, &end, 10);
    if (end == str || *end != '\0' || p < 0 || p > 65535) return 0;
    *pmin = (uint16_t)p;
    *pmax = (uint16_t)p;
    return 1;
}

static void parse_config_line(char *line, struct acl_config *cfg) {
    char *hash = strchr(line, '#');
    if (hash) *hash = '\0';

    char *p = trim_ws(line);
    if (*p == '\0') return;

    char *tok1 = p;
    char *tok2 = NULL;
    while (*p && !isspace((unsigned char)*p)) p++;
    if (*p) {
        *p++ = '\0';
        tok2 = trim_ws(p);
        if (*tok2 == '\0') tok2 = NULL;
        else {
            char *q = tok2;
            while (*q && !isspace((unsigned char)*q)) q++;
            if (*q != '\0') return; /* Reject lines with unexpected extra tokens */
        }
    }

    if (strcasecmp(tok1, "PROTECT") == 0 && tok2) {
        uint32_t net, mask;
        if (cfg->protect_count < MAX_PROTECTS && parse_cidr(tok2, &net, &mask)) {
            cfg->protects[cfg->protect_count].net  = net;
            cfg->protects[cfg->protect_count].mask = mask;
            cfg->protect_count++;
        }
        return;
    }
    if (strcasecmp(tok1, "BLOCK_IPV6_LOCAL") == 0 && tok2) {
        cfg->block_ipv6_local = atoi(tok2) ? 1 : 0;
        return;
    }
    if (strcasecmp(tok1, "LOG") == 0 && tok2) {
        cfg->log_level = atoi(tok2);
        return;
    }

    uint8_t allow = 1;
    char *spec = tok1;
    if (strcasecmp(tok1, "ALLOW") == 0 && tok2) {
        allow = 1;
        spec = tok2;
    } else if (strcasecmp(tok1, "DENY") == 0 && tok2) {
        allow = 0;
        spec = tok2;
    } else if (tok2 != NULL) {
        return; /* Reject malformed 2-token rule (e.g. "192.168.1.100 443") */
    }

    if (cfg->rule_count >= MAX_RULES) return;

    char spec_buf[128];
    int sn = snprintf(spec_buf, sizeof(spec_buf), "%s", spec);
    if (sn < 0 || (size_t)sn >= sizeof(spec_buf)) return;

    /* Extract trailing protocol suffix: TCP, UDP, ANY, or wildcard */
    uint8_t proto = PROTO_ANY;
    char *last_slash = strrchr(spec_buf, '/');
    if (last_slash) {
        const char *ps = last_slash + 1;
        if (strcasecmp(ps, "TCP") == 0) {
            proto = PROTO_TCP;
            *last_slash = '\0';
        } else if (strcasecmp(ps, "UDP") == 0) {
            proto = PROTO_UDP;
            *last_slash = '\0';
        } else if (strcasecmp(ps, "ANY") == 0 || strcmp(ps, "*") == 0) {
            proto = PROTO_ANY;
            *last_slash = '\0';
        }
    }

    /* Extract port or port range after ':' */
    uint16_t pmin = 0, pmax = 65535;
    char *colon = strchr(spec_buf, ':');
    if (colon) {
        *colon = '\0';
        if (!parse_ports(colon + 1, &pmin, &pmax)) return;
    }

    /* Parse IP or IP/CIDR */
    uint32_t net, mask;
    if (!parse_cidr(spec_buf, &net, &mask)) return;

    struct acl_rule *r = &cfg->rules[cfg->rule_count++];
    r->net      = net;
    r->mask     = mask;
    r->port_min = pmin;
    r->port_max = pmax;
    r->proto    = proto;
    r->allow    = allow;
}

static FILE *open_log_file_locked(void) {
    struct stat st;
    const char *mode = "a";
    if (stat(LOG_PATH, &st) == 0 && st.st_size > MAX_LOG_BYTES) {
        mode = "w";
    }
    return fopen(LOG_PATH, mode);
}

static void write_startup_fallback_log(const char *reason, int errnum) {
    pthread_mutex_lock(&g_log_lock);
    FILE *f = open_log_file_locked();
    if (f) {
        time_t now = time(NULL);
        fprintf(f, "[%ld] FALLBACK fail-closed: %s (errno=%d, path=%s)\n",
                (long)now, reason, errnum, CONFIG_PATH);
        fclose(f);
    }
    pthread_mutex_unlock(&g_log_lock);
}

static void write_log_line(const char *action, uint32_t ipv4, uint16_t port, uint8_t proto, const char *v6_str) {
    pthread_mutex_lock(&g_log_lock);
    FILE *f = open_log_file_locked();
    if (!f) {
        pthread_mutex_unlock(&g_log_lock);
        return;
    }

    time_t now = time(NULL);
    const char *pstr = (proto == PROTO_TCP) ? "TCP" : (proto == PROTO_UDP ? "UDP" : "OTHER");
    if (v6_str) {
        fprintf(f, "[%ld] %s [%s]:%u/%s\n", (long)now, action, v6_str, (unsigned)port, pstr);
    } else {
        struct in_addr in;
        in.s_addr = htonl(ipv4);
        char ipbuf[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &in, ipbuf, sizeof(ipbuf));
        fprintf(f, "[%ld] %s %s:%u/%s\n", (long)now, action, ipbuf, (unsigned)port, pstr);
    }
    fclose(f);
    pthread_mutex_unlock(&g_log_lock);
}

static void load_config_once(void) {
    real_connect = dlsym(RTLD_NEXT, "connect");
    real_sendto  = dlsym(RTLD_NEXT, "sendto");
    real_sendmsg = dlsym(RTLD_NEXT, "sendmsg");

    FILE *f = fopen(CONFIG_PATH, "r");
    if (!f) {
        int open_errno = errno;
        init_default_failclosed(&g_cfg);
        write_startup_fallback_log(open_errno == ENOENT ? "CONFIG_MISSING" : "CONFIG_UNREADABLE", open_errno);
        return;
    }

    struct acl_config tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.block_ipv6_local = 1;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (strchr(line, '\n') == NULL && !feof(f)) {
            int ch;
            while ((ch = fgetc(f)) != '\n' && ch != EOF) {
                /* Discard tail of overlong line so it is not parsed as a new rule */
            }
        }
        parse_config_line(line, &tmp);
    }
    fclose(f);

    if (tmp.protect_count == 0) {
        init_default_failclosed(&g_cfg);
        write_startup_fallback_log("NO_PROTECT_RULES", 0);
        return;
    }

    g_cfg = tmp;
}

static void ensure_init(void) {
    pthread_once(&g_init_once, load_config_once);
}

__attribute__((constructor))
static void init_xhttpd_acl(void) {
    /* Strip LD_PRELOAD before main() spawns threads or child processes (e.g. iptables) */
    const char *preload = getenv("LD_PRELOAD");
    if (preload && strcmp(preload, ACL_LIB_PATH) == 0) {
        unsetenv("LD_PRELOAD");
    }
    ensure_init();
}

static int is_ipv4_protected(uint32_t ipv4) {
    for (int i = 0; i < g_cfg.protect_count; i++) {
        if ((ipv4 & g_cfg.protects[i].mask) == g_cfg.protects[i].net) {
            return 1;
        }
    }
    return 0;
}

/* FakeIP pools (198.18.0.0/15, 10.255.0.0/16) must be blocked if embedded in IPv6 */
static int is_fakeip_v4(uint32_t ipv4) {
    return ((ipv4 & 0xFFFE0000U) == 0xC6120000U) || ((ipv4 & 0xFFFF0000U) == 0x0AFF0000U);
}

static int is_blocked_addr(int sockfd, const struct sockaddr *addr, socklen_t addrlen) {
    if (!addr) return 0;
    if (addr->sa_family != AF_INET && addr->sa_family != AF_INET6) return 0;

    uint32_t ipv4 = 0;
    uint16_t port = 0;
    int has_ipv4 = 0;
    int v4_from_v6 = 0;
    int is_v6_special = 0;
    const struct in6_addr *v6_addr = NULL;

    if (addr->sa_family == AF_INET && addrlen >= (socklen_t)sizeof(struct sockaddr_in)) {
        const struct sockaddr_in *in = (const struct sockaddr_in *)addr;
        ipv4 = ntohl(in->sin_addr.s_addr);
        port = ntohs(in->sin_port);
        has_ipv4 = 1;
    } else if (addr->sa_family == AF_INET6 && addrlen >= (socklen_t)sizeof(struct sockaddr_in6)) {
        const struct sockaddr_in6 *in6 = (const struct sockaddr_in6 *)addr;
        const uint8_t *b = in6->sin6_addr.s6_addr;
        port = ntohs(in6->sin6_port);
        v6_addr = &in6->sin6_addr;

        /* Parity with sniff_and_dial.c:check_destination_acl_ex() */
        if (IN6_IS_ADDR_LOOPBACK(&in6->sin6_addr) ||
            IN6_IS_ADDR_UNSPECIFIED(&in6->sin6_addr) ||
            IN6_IS_ADDR_LINKLOCAL(&in6->sin6_addr) ||
            IN6_IS_ADDR_SITELOCAL(&in6->sin6_addr) ||
            IN6_IS_ADDR_MULTICAST(&in6->sin6_addr) ||
            (b[0] & 0xfe) == 0xfc ||                                          /* ULA fc00::/7 */
            (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x0d && b[3] == 0xb8) || /* 2001:db8::/32 */
            (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x00 && b[3] == 0x00)) { /* Teredo 2001::/32 */
            is_v6_special = 1;
        } else {
            int first10_zero = 1;
            for (int i = 0; i < 10; i++) {
                if (b[i] != 0) { first10_zero = 0; break; }
            }
            if (first10_zero && ((b[10] == 0xff && b[11] == 0xff) || (b[10] == 0x00 && b[11] == 0x00))) {
                /* IPv4-mapped ::ffff:0:0/96 or IPv4-compatible ::/96 */
                uint32_t raw;
                memcpy(&raw, &b[12], sizeof(raw));
                ipv4 = ntohl(raw);
                has_ipv4 = 1;
                v4_from_v6 = 1;
            } else if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b) {
                /* NAT64 well-known 64:ff9b::/96 or local-use 64:ff9b:1::/48 */
                int wk = 1;
                for (int i = 4; i < 12; i++) {
                    if (b[i] != 0) { wk = 0; break; }
                }
                if (wk) {
                    uint32_t raw;
                    memcpy(&raw, &b[12], sizeof(raw));
                    ipv4 = ntohl(raw);
                    has_ipv4 = 1;
                    v4_from_v6 = 1;
                } else if (b[4] == 0x00 && b[5] == 0x01) {
                    is_v6_special = 1;
                }
            } else if (b[0] == 0x20 && b[1] == 0x02) {
                /* 6to4 2002::/16 embedded IPv4 */
                uint32_t raw;
                memcpy(&raw, &b[2], sizeof(raw));
                ipv4 = ntohl(raw);
                has_ipv4 = 1;
                v4_from_v6 = 1;
            }
        }
    } else {
        return 0;
    }

    int stype = 0;
    socklen_t slen = sizeof(stype);
    uint8_t proto = PROTO_ANY;
    if (getsockopt(sockfd, SOL_SOCKET, SO_TYPE, &stype, &slen) == 0) {
        if (stype == SOCK_STREAM) proto = PROTO_TCP;
        else if (stype == SOCK_DGRAM) proto = PROTO_UDP;
    }

    int blocked = 0;
    int matched_rule_or_protect = 0;

    /* Lock-free evaluation against immutable startup configuration */
    if (is_v6_special) {
        if (g_cfg.block_ipv6_local) {
            blocked = 1;
            matched_rule_or_protect = 1;
        }
    } else if (has_ipv4 && v4_from_v6) {
        if (g_cfg.block_ipv6_local && (is_ipv4_protected(ipv4) || is_fakeip_v4(ipv4))) {
            blocked = 1;
            matched_rule_or_protect = 1;
        }
    } else if (has_ipv4) {
        int decided = 0;
        for (int i = 0; i < g_cfg.rule_count; i++) {
            const struct acl_rule *r = &g_cfg.rules[i];
            if ((ipv4 & r->mask) == r->net &&
                port >= r->port_min && port <= r->port_max &&
                (r->proto == PROTO_ANY || r->proto == proto)) {
                blocked = r->allow ? 0 : 1;
                matched_rule_or_protect = 1;
                decided = 1;
                break;
            }
        }
        if (!decided && is_ipv4_protected(ipv4)) {
            blocked = 1;
            matched_rule_or_protect = 1;
        }
    }

    if ((g_cfg.log_level >= 2) || (g_cfg.log_level == 1 && matched_rule_or_protect)) {
        char v6buf[INET6_ADDRSTRLEN];
        const char *v6_str = NULL;
        if (v6_addr) {
            inet_ntop(AF_INET6, v6_addr, v6buf, sizeof(v6buf));
            v6_str = v6buf;
        }
        write_log_line(blocked ? "BLOCK" : "ALLOW", ipv4, port, proto, v6_str);
    }

    return blocked;
}

int connect(int sockfd, const struct sockaddr *addr, socklen_t addrlen) {
    int saved_errno = errno;
    ensure_init();
    if (!real_connect) real_connect = dlsym(RTLD_NEXT, "connect");
    if (!real_connect) {
        errno = ENOSYS;
        return -1;
    }
    if (is_blocked_addr(sockfd, addr, addrlen)) {
        errno = EACCES;
        return -1;
    }
    errno = saved_errno;
    return real_connect(sockfd, addr, addrlen);
}

ssize_t sendto(int sockfd, const void *buf, size_t len, int flags,
               const struct sockaddr *dest_addr, socklen_t addrlen) {
    int saved_errno = errno;
    ensure_init();
    if (!real_sendto) real_sendto = dlsym(RTLD_NEXT, "sendto");
    if (!real_sendto) {
        errno = ENOSYS;
        return -1;
    }
    if (dest_addr && is_blocked_addr(sockfd, dest_addr, addrlen)) {
        errno = EACCES;
        return -1;
    }
    errno = saved_errno;
    return real_sendto(sockfd, buf, len, flags, dest_addr, addrlen);
}

ssize_t sendmsg(int sockfd, const struct msghdr *msg, int flags) {
    int saved_errno = errno;
    ensure_init();
    if (!real_sendmsg) real_sendmsg = dlsym(RTLD_NEXT, "sendmsg");
    if (!real_sendmsg) {
        errno = ENOSYS;
        return -1;
    }
    if (msg && msg->msg_name &&
        is_blocked_addr(sockfd, (const struct sockaddr *)msg->msg_name, msg->msg_namelen)) {
        errno = EACCES;
        return -1;
    }
    errno = saved_errno;
    return real_sendmsg(sockfd, msg, flags);
}
