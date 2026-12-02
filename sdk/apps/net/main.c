/* NET.MEX - MiniOS 2.0 Ring-3 network CLI (Intel e1000 + ARP/ICMP/UDP).
 * 100% original MIT code. Built for both Clang and MiniCC (-O0):
 * no VLA, no compound literals, no function-local static const arrays.
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>

/* SYS_NET = 45: EAX=45, EBX=op, ECX=arg1, EDX=arg2, ret in EAX. */
static inline uint32_t sys_net3(uint32_t op, uint32_t a2, uint32_t a3)
{
    uint32_t ret;
    __asm__ __volatile__("int $0x80"
                         : "=a"(ret)
                         : "a"(45u), "b"(op), "c"(a2), "d"(a3)
                         : "memory", "cc");
    return ret;
}

#define NET_OP_INFO    0u
#define NET_OP_PING    1u
#define NET_OP_SET_CFG 2u
#define NET_OP_UDP     3u

struct user_netinfo {
    uint32_t present;
    uint32_t link_up;
    uint32_t ip;        /* host order: (a<<24)|(b<<16)|(c<<8)|d */
    uint32_t gateway;
    uint32_t netmask;
    uint32_t tx_pkts;
    uint32_t rx_pkts;
    uint8_t  mac[6];
    uint8_t  pad[2];
    uint32_t reserved;  /* keep sizeof == 40 */
};

struct user_udp_req {
    uint32_t dst_ip;
    uint16_t src_port;
    uint16_t dst_port;
    uint32_t tx_ptr;
    uint32_t tx_len;
    uint32_t rx_ptr;
    uint32_t rx_cap;
    uint32_t timeout_ms;
    uint32_t pad;       /* keep sizeof == 32 */
};

typedef char netinfo_size_check[(sizeof(struct user_netinfo) == 40u) ? 1 : -1];
typedef char udp_req_size_check[(sizeof(struct user_udp_req) == 32u) ? 1 : -1];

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
    struct user_netinfo info;
    uint32_t r;

    memset(&info, 0, sizeof(info));
    r = sys_net3(NET_OP_INFO, (uint32_t)&info, 0u);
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
        uint32_t r = sys_net3(NET_OP_PING, dst, 2000u);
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
    struct user_udp_req req;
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

    r = sys_net3(NET_OP_UDP, (uint32_t)&req, 0u);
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
    r = sys_net3(NET_OP_SET_CFG, (uint32_t)cfg, 0u);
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

static void usage(void)
{
    printf("MiniOS Net 2.0\n");
    printf("  net info\n");
    printf("  net ping <a.b.c.d> [count]\n");
    printf("  net udp <a.b.c.d> <port> <msg>\n");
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
