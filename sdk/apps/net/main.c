/* NET.MEX - MiniOS 2.0 Ring-3 network CLI (Intel e1000 + ARP/ICMP/UDP/DNS/TCP/HTTP).
 * 100% original MIT code. Built for both Clang and MiniCC (-O0):
 * no VLA, no compound literals, no function-local static const arrays.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <minios.h>

/* SYS_NET: EAX=MINIOS_SYS_NET, EBX=op, ECX=arg1, EDX=arg2, ret in EAX. */
static inline uint32_t sys_net3(uint32_t op, uint32_t a2, uint32_t a3)
{
    uint32_t ret;
    __asm__ __volatile__("int $0x80"
                         : "=a"(ret)
                         : "a"(MINIOS_SYS_NET), "b"(op), "c"(a2), "d"(a3)
                         : "memory", "cc");
    return ret;
}

typedef char netinfo_size_check[(sizeof(struct minios_netinfo) == 40u) ? 1 : -1];
typedef char udp_req_size_check[(sizeof(struct minios_udp_req) == 32u) ? 1 : -1];
typedef char dns_req_size_check[(sizeof(struct minios_dns_req) == 144u) ? 1 : -1];
typedef char tcp_req_size_check[(sizeof(struct minios_tcp_req) == 24u) ? 1 : -1];

static char g_http_req[512];
static char g_http_hdr[2048];
static char g_http_rx[1400];

static int parse_ip(const char *s, uint32_t *out)
{
    uint32_t part[4];
    uint32_t v = 0u;
    int n = 0;
    int digits = 0;
    const char *p;

    if (s == 0 || out == 0)
        return -1;
    for (p = s; ; p++) {
        char c = *p;
        if (c >= '0' && c <= '9') {
            v = v * 10u + (uint32_t)(c - '0');
            if (v > 255u)
                return -1;
            digits = 1;
        } else if (c == '.' || c == '\0') {
            if (!digits || n > 3)
                return -1;
            part[n] = v;
            n++;
            v = 0u;
            digits = 0;
            if (c == '\0')
                break;
        } else {
            return -1;
        }
    }
    if (n != 4)
        return -1;
    *out = (part[0] << 24) | (part[1] << 16) | (part[2] << 8) | part[3];
    return 0;
}

static int parse_uint(const char *s, uint32_t *out)
{
    uint32_t v = 0u;
    int digits = 0;
    const char *p;

    if (s == 0 || out == 0)
        return -1;
    for (p = s; *p != '\0'; p++) {
        if (*p < '0' || *p > '9')
            return -1;
        v = v * 10u + (uint32_t)(*p - '0');
        if (v > 1000000u)
            return -1;
        digits = 1;
    }
    if (!digits)
        return -1;
    *out = v;
    return 0;
}

static void print_ip(uint32_t ip)
{
    printf("%u.%u.%u.%u",
           (unsigned)((ip >> 24) & 0xFFu),
           (unsigned)((ip >> 16) & 0xFFu),
           (unsigned)((ip >> 8) & 0xFFu),
           (unsigned)(ip & 0xFFu));
}

static int cmd_info(void)
{
    struct minios_netinfo info;
    uint32_t r;

    memset(&info, 0, sizeof(info));
    r = sys_net3(MINIOS_NET_OP_INFO, (uint32_t)&info, 0u);
    if (r == 0xFFFFFFFFu) {
        printf("net info: syscall failed\n");
        return 1;
    }
    if (info.present)
        printf("NIC: Intel e1000\n");
    else
        printf("NIC: none\n");

    printf("MAC: %02x:%02x:%02x:%02x:%02x:%02x\n",
           (unsigned)info.mac[0], (unsigned)info.mac[1],
           (unsigned)info.mac[2], (unsigned)info.mac[3],
           (unsigned)info.mac[4], (unsigned)info.mac[5]);
    if (info.link_up)
        printf("Link: UP\n");
    else
        printf("Link: DOWN\n");

    printf("IP: ");
    print_ip(info.ip);
    printf("\nMask: ");
    print_ip(info.netmask);
    printf("\nGW: ");
    print_ip(info.gateway);
    printf("\n");
    printf("TX pkts: %u\n", (unsigned)info.tx_pkts);
    printf("RX pkts: %u\n", (unsigned)info.rx_pkts);
    return info.present ? 0 : 1;
}

static int cmd_ping(const char *ip_s, const char *count_s, int have_count)
{
    uint32_t dst;
    uint32_t count = 3u;
    uint32_t sent = 0u;
    uint32_t recv = 0u;
    uint32_t i;

    if (parse_ip(ip_s, &dst) != 0) {
        printf("net ping: bad IP address\n");
        return 2;
    }
    if (have_count && parse_uint(count_s, &count) != 0) {
        printf("net ping: bad count\n");
        return 2;
    }
    if (count == 0u || count > 100u)
        count = 3u;

    for (i = 0u; i < count; i++) {
        uint32_t r = sys_net3(MINIOS_NET_OP_PING, dst, 2000u);
        sent++;
        if (r != 0xFFFFFFFFu) {
            recv++;
            printf("Reply from ");
            print_ip(dst);
            printf(": time=%ums\n", (unsigned)r);
        } else {
            printf("Request timed out: ");
            print_ip(dst);
            printf("\n");
        }
    }
    printf("Sent = %u, Received = %u\n", (unsigned)sent, (unsigned)recv);
    return recv > 0u ? 0 : 1;
}

static int cmd_udp(const char *ip_s, const char *port_s, const char *msg)
{
    struct minios_udp_req req;
    uint32_t dst;
    uint32_t port;
    char rxbuf[1401];
    uint32_t r;

    if (parse_ip(ip_s, &dst) != 0) {
        printf("net udp: bad IP address\n");
        return 2;
    }
    if (parse_uint(port_s, &port) != 0 || port == 0u || port > 65535u) {
        printf("net udp: bad port\n");
        return 2;
    }
    if (msg == 0 || msg[0] == '\0') {
        printf("net udp: empty message\n");
        return 2;
    }

    rxbuf[0] = '\0';
    memset(&req, 0, sizeof(req));
    req.dst_ip = dst;
    req.src_port = (uint16_t)40000u;
    req.dst_port = (uint16_t)port;
    req.tx_ptr = (uint32_t)msg;
    req.tx_len = (uint32_t)strlen(msg);
    req.rx_ptr = (uint32_t)rxbuf;
    req.rx_cap = (uint32_t)(sizeof(rxbuf) - 1u);
    req.timeout_ms = 2000u;

    r = sys_net3(MINIOS_NET_OP_UDP, (uint32_t)&req, 0u);
    if (r == 0xFFFFFFFFu) {
        printf("UDP timeout\n");
        return 1;
    }
    if (r > sizeof(rxbuf) - 1u)
        r = (uint32_t)(sizeof(rxbuf) - 1u);
    rxbuf[r] = '\0';
    printf("UDP reply (%u B): %s\n", (unsigned)r, rxbuf);
    return 0;
}

static int cmd_ip(const char *ip_s, const char *gw_s, const char *mask_s, int have_mask)
{
    uint32_t cfg[3];
    uint32_t r;

    if (parse_ip(ip_s, &cfg[0]) != 0) {
        printf("net ip: bad IP address\n");
        return 2;
    }
    if (parse_ip(gw_s, &cfg[1]) != 0) {
        printf("net ip: bad gateway\n");
        return 2;
    }
    cfg[2] = 0xFFFFFF00u;
    if (have_mask && parse_ip(mask_s, &cfg[2]) != 0) {
        printf("net ip: bad netmask\n");
        return 2;
    }
    r = sys_net3(MINIOS_NET_OP_SET_CFG, (uint32_t)cfg, 0u);
    if (r == 0xFFFFFFFFu) {
        printf("net ip: configuration failed\n");
        return 1;
    }
    printf("IP: ");
    print_ip(cfg[0]);
    printf(" Mask: ");
    print_ip(cfg[2]);
    printf(" GW: ");
    print_ip(cfg[1]);
    printf("\n");
    return 0;
}

static int hdr_says_chunked(const char *hdr, int hend);

static int resolve_host(const char *host, uint32_t dns_ip, uint16_t dns_port, uint32_t *out_ip)
{
    struct minios_dns_req req;
    size_t len;
    uint32_t r;

    if (parse_ip(host, out_ip) == 0)
        return 0;
    len = strlen(host);
    if (len == 0u || len >= sizeof(req.host))
        return -1;
    memset(&req, 0, sizeof(req));
    memcpy(req.host, host, len + 1u);
    req.dns_ip = dns_ip;
    req.dns_port = dns_port;
    req.timeout_ms = 3000u;
    r = sys_net3(MINIOS_NET_OP_DNS, (uint32_t)&req, 0u);
    if (r != 0u)
        return -1;
    *out_ip = req.out_ip;
    return 0;
}

static int cmd_dns(const char *host, const char *dns_s, int have_dns)
{
    uint32_t dns_ip = 0u;
    uint16_t dns_port = 0u;
    uint32_t out_ip = 0u;

    if (have_dns) {
        const char *colon = strchr(dns_s, ':');
        if (colon) {
            char ipbuf[32];
            size_t ilen = (size_t)(colon - dns_s);
            uint32_t pv = 0u;
            if (ilen == 0u || ilen >= sizeof(ipbuf) ||
                parse_uint(colon + 1, &pv) != 0 || pv == 0u || pv > 65535u) {
                printf("net dns: bad DNS IP:port\n");
                return 2;
            }
            memcpy(ipbuf, dns_s, ilen);
            ipbuf[ilen] = '\0';
            if (parse_ip(ipbuf, &dns_ip) != 0) {
                printf("net dns: bad DNS IP\n");
                return 2;
            }
            dns_port = (uint16_t)pv;
        } else if (parse_ip(dns_s, &dns_ip) != 0) {
            printf("net dns: bad DNS IP\n");
            return 2;
        }
    }
    if (resolve_host(host, dns_ip, dns_port, &out_ip) != 0) {
        printf("DNS lookup failed: %s\n", host);
        return 1;
    }
    printf("%s -> ", host);
    print_ip(out_ip);
    printf("\n");
    return 0;
}

static int parse_http_url(const char *url, char *host, size_t host_cap,
                          uint16_t *port_out, char *path, size_t path_cap)
{
    const char *p = url;
    size_t hlen = 0u;
    uint32_t port = 80u;

    if (strncmp(p, "http://", 7) == 0)
        p += 7;
    while (*p != '\0' && *p != '/' && *p != ':') {
        if (hlen + 1u >= host_cap)
            return -1;
        host[hlen++] = *p++;
    }
    host[hlen] = '\0';
    if (hlen == 0u)
        return -1;
    if (*p == ':') {
        char pbuf[8];
        size_t plen = 0u;
        p++;
        while (*p != '\0' && *p != '/') {
            if (plen + 1u >= sizeof(pbuf))
                return -1;
            pbuf[plen++] = *p++;
        }
        pbuf[plen] = '\0';
        if (parse_uint(pbuf, &port) != 0 || port == 0u || port > 65535u)
            return -1;
    }
    *port_out = (uint16_t)port;
    if (*p == '/') {
        size_t l = strlen(p);
        if (l + 1u > path_cap)
            l = path_cap - 1u;
        memcpy(path, p, l);
        path[l] = '\0';
    } else {
        path[0] = '/';
        path[1] = '\0';
    }
    return 0;
}

static int find_header_end(const char *buf, int len)
{
    int i;
    for (i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' &&
            buf[i + 2] == '\r' && buf[i + 3] == '\n')
            return i + 4;
    }
    return -1;
}

/* Parse a Content-Length header from a complete (not NUL-terminated) header
 * block.  Returns 1 and stores the value when the header is present. */
static int header_content_length(const char *hdr, int len, uint32_t *out)
{
    const char *lit = "content-length:";
    int i, k;
    for (i = 0; i < len; i++) {
        int match = 1;
        uint32_t v = 0u;
        int digits = 0;
        const char *p;
        if (i > 0 && hdr[i - 1] != '\n')
            continue;   /* headers always start right after a line break */
        for (k = 0; lit[k]; k++) {
            char a, b;
            if (i + k >= len) { match = 0; break; }
            a = hdr[i + k];
            b = lit[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) { match = 0; break; }
        }
        if (!match)
            continue;
        p = hdr + i + k;
        while (p < hdr + len && (*p == ' ' || *p == '\t'))
            p++;
        while (p < hdr + len && *p >= '0' && *p <= '9') {
            if (v > 200000000u)
                return 0;   /* nonsense length: ignore rather than overflow */
            v = v * 10u + (uint32_t)(*p - '0');
            digits++;
            p++;
        }
        if (digits > 0) {
            while (p < hdr + len && (*p == ' ' || *p == '\t'))
                p++;
            if (p >= hdr + len || *p == '\r' || *p == '\n') {
                *out = v;
                return 1;
            }
        }
    }
    return 0;
}

static int cmd_get(const char *url, const char *out_path)
{
    char host[128];
    char path[256];
    uint16_t port = 80u;
    uint32_t dst_ip = 0u;
    struct minios_tcp_req req;
    uint32_t h;
    int req_len;
    int hdr_len = 0;
    int hdr_done = 0;
    uint32_t body_bytes = 0u;
    uint32_t printed = 0u;
    uint32_t content_len = 0u;
    int have_content_len = 0;
    int incomplete = 0;   /* body ended on a timeout/error or short of Content-Length */
    FILE *fp = (FILE *)0;

    if (parse_http_url(url, host, sizeof(host), &port, path, sizeof(path)) != 0) {
        printf("net get: bad URL (expected http://host[:port][/path])\n");
        return 2;
    }
    if (resolve_host(host, 0u, 0u, &dst_ip) != 0) {
        printf("net get: DNS failed for %s\n", host);
        return 1;
    }

    memset(&req, 0, sizeof(req));
    req.dst_ip = dst_ip;
    req.dst_port = port;
    req.timeout_ms = 5000u;
    h = sys_net3(MINIOS_NET_OP_TCP_CONNECT, (uint32_t)&req, 0u);
    if (h == 0xFFFFFFFFu) {
        printf("net get: TCP connect failed\n");
        return 1;
    }

    if (port != 80u) {
        req_len = snprintf(g_http_req, sizeof(g_http_req),
                           "GET %s HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\nUser-Agent: MiniOS/2.0\r\n\r\n",
                           path, host, (unsigned)port);
    } else {
        req_len = snprintf(g_http_req, sizeof(g_http_req),
                           "GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\nUser-Agent: MiniOS/2.0\r\n\r\n",
                           path, host);
    }
    if (req_len <= 0 || req_len >= (int)sizeof(g_http_req)) {
        (void)sys_net3(MINIOS_NET_OP_TCP_CLOSE, h, 0u);
        return 1;
    }

    memset(&req, 0, sizeof(req));
    req.handle = (uint16_t)h;
    req.buf_ptr = (uint32_t)g_http_req;
    req.len = (uint32_t)req_len;
    req.timeout_ms = 5000u;
    if (sys_net3(MINIOS_NET_OP_TCP_SEND, (uint32_t)&req, 0u) == 0xFFFFFFFFu) {
        printf("net get: TCP send failed\n");
        (void)sys_net3(MINIOS_NET_OP_TCP_CLOSE, h, 0u);
        return 1;
    }

    if (out_path != (const char *)0) {
        fp = fopen(out_path, "wb");
        if (!fp) {
            printf("net get: cannot open %s for write\n", out_path);
            (void)sys_net3(MINIOS_NET_OP_TCP_CLOSE, h, 0u);
            return 1;
        }
    }

    int werr = 0;      /* a short fwrite means the body on disk is incomplete */
    int fatal = 0;     /* stream we cannot represent (header too large, chunked) */
    for (;;) {
        uint32_t n;
        memset(&req, 0, sizeof(req));
        req.handle = (uint16_t)h;
        req.buf_ptr = (uint32_t)g_http_rx;
        req.len = (uint32_t)sizeof(g_http_rx);
        req.timeout_ms = 5000u;
        n = sys_net3(MINIOS_NET_OP_TCP_RECV, (uint32_t)&req, 0u);
        if (n == 0u)
            break;
        if (n == 0xFFFFFFFFu) {
            if (!hdr_done) {
                printf("net get: TCP recv timeout\n");
                if (fp) fclose(fp);
                (void)sys_net3(MINIOS_NET_OP_TCP_CLOSE, h, 0u);
                return 1;
            }
            /* Timeout/error after the headers is NOT a clean EOF: the body on
             * disk stops wherever the last packet ended. */
            incomplete = 1;
            break;
        }
        if (!hdr_done) {
            int copy_n = (int)n;
            int hend;
            /* Copy what fits first and only then look for the terminator: the
             * header may span packets, so "hdr_len + n exceeds the buffer"
             * says nothing about the header's real length.  Truncating here is
             * what lets a 1200-byte header split across 1000+1400-byte reads
             * still be found. */
            if (hdr_len + copy_n > (int)sizeof(g_http_hdr))
                copy_n = (int)sizeof(g_http_hdr) - hdr_len;
            memcpy(g_http_hdr + hdr_len, g_http_rx, (size_t)copy_n);
            hdr_len += copy_n;
            hend = find_header_end(g_http_hdr, hdr_len);
            if (hend < 0 && hdr_len >= (int)sizeof(g_http_hdr)) {
                /* Buffer full and still no CRLFCRLF: now it really is too
                 * large, and we cannot know where the body starts. */
                printf("net get: response header larger than %u bytes\n",
                       (unsigned)sizeof(g_http_hdr));
                fatal = 1;
                break;
            }
            if (hend >= 0) {
                int slen = 0;
                int extra;
                while (slen < hend && g_http_hdr[slen] != '\r' && g_http_hdr[slen] != '\n')
                    slen++;
                printf("HTTP: %.*s\n", slen, g_http_hdr);
                if (hdr_says_chunked(g_http_hdr, hend)) {
                    printf("net get: Transfer-Encoding: chunked is not supported\n");
                    fatal = 1;
                    break;
                }
                hdr_done = 1;
                if (header_content_length(g_http_hdr, hend, &content_len))
                    have_content_len = 1;
                extra = hdr_len - hend;
                if (extra > 0) {
                    if (fp) {
                        if (fwrite(g_http_hdr + hend, 1, (size_t)extra, fp) != (size_t)extra)
                            werr = 1;
                    } else {
                        int k;
                        for (k = 0; k < extra && printed < 2048u; k++, printed++)
                            putchar(g_http_hdr[hend + k]);
                    }
                    body_bytes += (uint32_t)extra;
                }
                if ((int)n > copy_n) {
                    int rem = (int)n - copy_n;
                    if (fp) {
                        if (fwrite(g_http_rx + copy_n, 1, (size_t)rem, fp) != (size_t)rem)
                            werr = 1;
                    } else {
                        int k;
                        for (k = 0; k < rem && printed < 2048u; k++, printed++)
                            putchar(g_http_rx[copy_n + k]);
                    }
                    body_bytes += (uint32_t)rem;
                }
            }
        } else {
            if (fp) {
                if (fwrite(g_http_rx, 1, (size_t)n, fp) != (size_t)n)
                    werr = 1;
            } else {
                uint32_t k;
                for (k = 0u; k < n && printed < 2048u; k++, printed++)
                    putchar(g_http_rx[k]);
            }
            body_bytes += n;
        }
        if (have_content_len && body_bytes >= content_len)
            break;   /* full Content-Length body received */
    }

    (void)sys_net3(MINIOS_NET_OP_TCP_CLOSE, h, 0u);
    if (hdr_done && have_content_len && body_bytes < content_len)
        incomplete = 1;
    if (fp) {
        fclose(fp);
        if (incomplete) {
            if (have_content_len)
                printf("net get: download timed out / incomplete (%u of %u bytes) -> %s\n",
                       (unsigned)body_bytes, (unsigned)content_len, out_path);
            else
                printf("net get: download timed out / incomplete after %u bytes -> %s\n",
                       (unsigned)body_bytes, out_path);
        } else if (fatal) {
            printf("net get: aborted, %u bytes written to %s are incomplete\n",
                   (unsigned)body_bytes, out_path);
        } else if (werr) {
            printf("net get: write failed after %u bytes (disk full?)\n",
                   (unsigned)body_bytes);
        } else {
            printf("Saved %u bytes -> %s\n", (unsigned)body_bytes, out_path);
        }
    } else {
        if (incomplete) {
            if (have_content_len)
                printf("\nnet get: download timed out / incomplete (%u of %u bytes)\n",
                       (unsigned)body_bytes, (unsigned)content_len);
            else
                printf("\nnet get: download timed out / incomplete after %u bytes\n",
                       (unsigned)body_bytes);
        } else {
            printf("\n[%u bytes received]\n", (unsigned)body_bytes);
        }
    }
    if (fatal || werr || incomplete)
        return 1;
    return hdr_done ? 0 : 1;
}

/* Case-insensitive match of a NUL-terminated literal within avail bytes.
 * Returns 1 when all of lit matched, so callers never read past their window. */
static int ci_prefix(const char *s, int avail, const char *lit)
{
    int k = 0;
    while (lit[k]) {
        char a, b;
        if (k >= avail)
            return 0;
        a = s[k];
        b = lit[k];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b)
            return 0;
        k++;
    }
    return 1;
}

static int hdr_says_chunked(const char *hdr, int hend)
{
    int i, j;
    for (i = 0; i + 18 <= hend; i++) {
        if (!ci_prefix(hdr + i, hend - i, "transfer-encoding:"))
            continue;
        j = i + 18;
        while (j < hend && hdr[j] != '\r' && hdr[j] != '\n') {
            if (ci_prefix(hdr + j, hend - j, "chunked"))
                return 1;
            j++;
        }
    }
    return 0;
}

static void usage(void)
{
    printf("MiniOS Net 2.0\n");
    printf("  net info\n");
    printf("  net ping <a.b.c.d> [count]\n");
    printf("  net udp <a.b.c.d> <port> <msg>\n");
    printf("  net dns <host> [dns_ip]\n");
    printf("  net get <http://host[:port]/path> [out_file]\n");
    printf("  net ip <ip> <gw> [mask]\n");
}

int main(int argc, char **argv)
{
    int i = 1;
    const char *cmd;

    if (argc > 2 && strcmp(argv[1], "net") == 0)
        i = 2;
    if (i >= argc)
        return cmd_info();

    cmd = argv[i];
    if (strcmp(cmd, "info") == 0)
        return cmd_info();
    if (strcmp(cmd, "ping") == 0) {
        if (i + 1 >= argc) {
            printf("net ping: missing address\n");
            return 2;
        }
        return cmd_ping(argv[i + 1],
                        (i + 2 < argc) ? argv[i + 2] : (const char *)0,
                        (i + 2 < argc));
    }
    if (strcmp(cmd, "udp") == 0) {
        if (i + 3 >= argc) {
            printf("net udp: need <ip> <port> <msg>\n");
            return 2;
        }
        return cmd_udp(argv[i + 1], argv[i + 2], argv[i + 3]);
    }
    if (strcmp(cmd, "dns") == 0) {
        if (i + 1 >= argc) {
            printf("net dns: missing host\n");
            return 2;
        }
        return cmd_dns(argv[i + 1],
                       (i + 2 < argc) ? argv[i + 2] : (const char *)0,
                       (i + 2 < argc));
    }
    if (strcmp(cmd, "get") == 0) {
        if (i + 1 >= argc) {
            printf("net get: missing URL\n");
            return 2;
        }
        return cmd_get(argv[i + 1],
                       (i + 2 < argc) ? argv[i + 2] : (const char *)0);
    }
    if (strcmp(cmd, "ip") == 0) {
        if (i + 2 >= argc) {
            printf("net ip: need <ip> <gw> [mask]\n");
            return 2;
        }
        return cmd_ip(argv[i + 1], argv[i + 2],
                      (i + 3 < argc) ? argv[i + 3] : (const char *)0,
                      (i + 3 < argc));
    }

    usage();
    return 2;
}
