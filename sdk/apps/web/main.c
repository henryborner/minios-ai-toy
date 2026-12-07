/* MiniOS 2.0 Lightweight HTTP/HTML Browser (sdk/apps/web/main.c)
 *
 * Native 32bpp Ring-3 web browser built on <ui_kit.h> and Phase N1 DNS/TCP:
 *   - Top navigation bar: Back, Reload, Home, editable URL bar, Go
 *   - HTTP/1.1 GET over SYS_NET (DNS + TCP), plus about:home and local HTML files
 *   - Clean HTML renderer: strips <script>/<style>/comments, decodes entities,
 *     renders <title>, <h1>-<h3>, <p>, <br>, <hr>, <li>, <pre>, and clickable
 *     <a href="..."> hyperlinks (absolute & relative URLs) with vertical scrollbar
 *
 * 100% original MIT code. MiniCC --slim -O1 --gui safe (no VLA, no compound literals).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <minios.h>
#include <ui_kit.h>

#define MENU_H     22
#define NAV_H      32
#define STATUS_H   22
#define SB_W       16
#define LINE_H     16
#define PAD_X      12
#define PAD_Y       8

#define RAW_MAX    32768
#define MAX_LINES  512
#define LINE_CHARS 104
#define MAX_LINKS  96
#define MAX_HIST   16

#define ST_NORMAL  0
#define ST_H1      1
#define ST_H2      2
#define ST_H3      3
#define ST_PRE     4
#define ST_HR      5
#define ST_LINK    6

struct web_line {
    char     text[LINE_CHARS];
    uint8_t  style;
    uint8_t  indent;
    int16_t  link_idx;
};

struct web_link {
    char href[192];
};

static char            g_raw[RAW_MAX + 1];
static char            g_http_req[512];
static char            g_http_rx[1400];
static struct web_line g_lines[MAX_LINES];
static int             g_nlines = 0;
static struct web_link g_links[MAX_LINKS];
static int             g_nlinks = 0;

static char g_url_bar[256] = "about:home";
static char g_cur_url[256] = "about:home";
static char g_cur_host[128] = "";
static uint16_t g_cur_port = 80u;
static char g_cur_path[192] = "/";
static char g_title[64] = "MiniOS Web";
static char g_status[256] = "Ready";
static int  g_scroll = 0;
static int  g_hov_link = -1;

static char g_hist[MAX_HIST][256];
static int  g_hist_n = 0;
static char g_fwd[MAX_HIST][256];
static int  g_fwd_n = 0;
static int  g_win_w = 600;
static int  g_win_h = 400;

static const char *const k_home_html =
    "<html><head><title>MiniOS Web 2.0</title></head><body>"
    "<h1>MiniOS Web 2.0</h1>"
    "<p>Lightweight native HTTP/1.1 &amp; HTML browser running inside a 1.44 MB floppy OS.</p>"
    "<hr>"
    "<h2>Quick Guide</h2>"
    "<li>Type an address like http://10.0.2.2:8080/ in the bar above and press Enter.</li>"
    "<li>Click blue underlined links to navigate; use Back, Reload, or Home anytime.</li>"
    "<li>You can also open local HTML files such as D:/PAGE.HTM directly.</li>"
    "<li>Press Up/Down to scroll or Ctrl+Q to close.</li>"
    "<hr>"
    "<p>Built on MiniOS e1000 + ARP/ICMP/UDP/DNS/TCP + UIKit 32bpp.</p>"
    "<a href=\"about:help\">Open Local Help Page</a>"
    "</body></html>";

static const char *const k_help_html =
    "<html><head><title>MiniOS Web Help</title></head><body>"
    "<h1>Browser Help</h1>"
    "<p>Supported HTML tags: title, h1-h3, p, br, hr, li, pre, and clickable a href links.</p>"
    "<p>Script and style blocks are automatically stripped for clean reading.</p>"
    "<pre>Example CLI launch:\n  web http://10.0.2.2:8080/index.html\n  web D:/PAGE.HTM</pre>"
    "<a href=\"about:home\">Back to MiniOS Web Home</a>"
    "</body></html>";

static inline uint32_t sys_net3(uint32_t op, uint32_t a2, uint32_t a3)
{
    uint32_t ret;
    __asm__ __volatile__("int $0x80"
                         : "=a"(ret)
                         : "a"(MINIOS_SYS_NET), "b"(op), "c"(a2), "d"(a3)
                         : "memory", "cc");
    return ret;
}

static char to_lower_ch(char c)
{
    if (c >= 'A' && c <= 'Z')
        return (char)(c + 32);
    return c;
}

static int ci_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (to_lower_ch(*a++) != to_lower_ch(*b++))
            return 0;
    }
    return *a == '\0' && *b == '\0';
}

static int ci_starts(const char *s, const char *pre)
{
    while (*pre) {
        if (!*s || to_lower_ch(*s) != to_lower_ch(*pre))
            return 0;
        s++;
        pre++;
    }
    return 1;
}

static int parse_ip(const char *s, uint32_t *out)
{
    uint32_t part[4];
    uint32_t v = 0u;
    int n = 0, digits = 0;
    const char *p;
    if (!s || !out) return -1;
    for (p = s; ; p++) {
        char c = *p;
        if (c >= '0' && c <= '9') {
            v = v * 10u + (uint32_t)(c - '0');
            if (v > 255u) return -1;
            digits = 1;
        } else if (c == '.' || c == '\0') {
            if (!digits || n > 3) return -1;
            part[n++] = v;
            v = 0u;
            digits = 0;
            if (c == '\0') break;
        } else {
            return -1;
        }
    }
    if (n != 4) return -1;
    *out = (part[0] << 24) | (part[1] << 16) | (part[2] << 8) | part[3];
    return 0;
}

static int parse_uint(const char *s, uint32_t *out)
{
    uint32_t v = 0u;
    int digits = 0;
    if (!s || !out) return -1;
    while (*s) {
        if (*s < '0' || *s > '9') return -1;
        v = v * 10u + (uint32_t)(*s - '0');
        if (v > 65535u) return -1;
        digits = 1;
        s++;
    }
    if (!digits) return -1;
    *out = v;
    return 0;
}

static int parse_http_url(const char *url, char *host, size_t hcap,
                          uint16_t *port_out, char *path, size_t pcap)
{
    const char *p = url;
    size_t hl = 0u;
    uint32_t port = 80u;
    if (ci_starts(p, "http://"))
        p += 7;
    while (*p && *p != '/' && *p != ':') {
        if (hl + 1u >= hcap) return -1;
        host[hl++] = *p++;
    }
    host[hl] = '\0';
    if (hl == 0u) return -1;
    if (*p == ':') {
        char pbuf[8];
        size_t pl = 0u;
        p++;
        while (*p && *p != '/') {
            if (pl + 1u >= sizeof(pbuf)) return -1;
            pbuf[pl++] = *p++;
        }
        pbuf[pl] = '\0';
        if (parse_uint(pbuf, &port) != 0 || port == 0u)
            return -1;
    }
    *port_out = (uint16_t)port;
    if (*p == '/') {
        size_t l = strlen(p);
        if (l + 1u > pcap) l = pcap - 1u;
        memcpy(path, p, l);
        path[l] = '\0';
    } else {
        path[0] = '/';
        path[1] = '\0';
    }
    return 0;
}

static int resolve_host(const char *host, uint32_t *out_ip)
{
    struct minios_dns_req req;
    size_t len;
    if (parse_ip(host, out_ip) == 0)
        return 0;
    len = strlen(host);
    if (len == 0u || len >= sizeof(req.host))
        return -1;
    memset(&req, 0, sizeof(req));
    memcpy(req.host, host, len + 1u);
    req.timeout_ms = 3000u;
    if (sys_net3(MINIOS_NET_OP_DNS, (uint32_t)&req, 0u) != 0u)
        return -1;
    *out_ip = req.out_ip;
    return 0;
}

static void resolve_href(const char *href, char *out, size_t cap)
{
    char ref[192];
    char dir[192];
    size_t rl = 0u;
    const char *p;
    char *cut;

    if (!href || !href[0]) {
        out[0] = '\0';
        return;
    }
    if (ci_starts(href, "http://") || ci_starts(href, "https://") ||
        ci_starts(href, "about:")) {
        /* https is passed through untouched rather than joined to the current
         * host: fetch_http_once() then rejects it with a clear message instead
         * of us building http://host/https://... ; strip any #fragment. */
        size_t fl = 0u;
        for (p = href; *p && *p != '#'; p++) {
            if (fl + 1u < cap)
                out[fl++] = *p;
        }
        if (cap > 0u)
            out[fl] = '\0';
        return;
    }
    if (href[0] == '/' && href[1] == '/') {
        /* Protocol-relative reference: keep the current scheme, which for
         * this build is always plain http, and strip any #fragment. */
        size_t fl = 0u;
        for (p = href; *p && *p != '#'; p++) {
            if (fl + 1u < sizeof(ref))
                ref[fl++] = *p;
        }
        ref[fl] = '\0';
        snprintf(out, cap, "http:%s", ref);
        return;
    }
    /* Strip #fragment always; preserve ?query for HTTP links, and strip ?query
     * for local-file paths where query strings are not part of filenames. */
    for (p = href; *p && *p != '#' && (g_cur_host[0] || *p != '?'); p++) {
        if (rl + 1u < sizeof(ref))
            ref[rl++] = *p;
    }
    ref[rl] = '\0';

    if (!g_cur_host[0]) {
        /* Local-file page: keep the link relative, stripped of ?query/#frag. */
        snprintf(out, cap, "%s", ref);
        return;
    }
    if (rl == 0u || ref[0] == '?') {
        /* Query/fragment-only reference: stay on the current document path.
         * Fragment-only (#top) preserves the existing ?query; ?query replaces it. */
        snprintf(dir, sizeof(dir), "%s", g_cur_path);
        cut = dir;
        while (*cut && *cut != '#' && (rl == 0u || *cut != '?'))
            cut++;
        *cut = '\0';
        if (g_cur_port != 80u)
            snprintf(out, cap, "http://%s:%u%s%s", g_cur_host, (unsigned)g_cur_port, dir, ref);
        else
            snprintf(out, cap, "http://%s%s%s", g_cur_host, dir, ref);
        return;
    }
    if (ref[0] == '/') {
        if (g_cur_port != 80u)
            snprintf(out, cap, "http://%s:%u%s", g_cur_host, (unsigned)g_cur_port, ref);
        else
            snprintf(out, cap, "http://%s%s", g_cur_host, ref);
        return;
    }
    snprintf(dir, sizeof(dir), "%s", g_cur_path);
    cut = dir;
    while (*cut && *cut != '?' && *cut != '#')
        cut++;
    *cut = '\0';
    char *slash = strrchr(dir, '/');
    if (slash)
        slash[1] = '\0';
    else {
        dir[0] = '/';
        dir[1] = '\0';
    }
    if (g_cur_port != 80u)
        snprintf(out, cap, "http://%s:%u%s%s", g_cur_host, (unsigned)g_cur_port, dir, ref);
    else
        snprintf(out, cap, "http://%s%s%s", g_cur_host, dir, ref);
}

/* ---- HTML parser & line layout ---- */
static void push_line(const char *txt, uint8_t style, uint8_t indent, int16_t link_idx)
{
    if (g_nlines >= MAX_LINES) return;
    struct web_line *ln = &g_lines[g_nlines++];
    size_t n = strlen(txt);
    if (n >= LINE_CHARS) n = LINE_CHARS - 1;
    memcpy(ln->text, txt, n);
    ln->text[n] = '\0';
    ln->style = style;
    ln->indent = indent;
    ln->link_idx = link_idx;
}

static void push_blank_if_needed(void)
{
    if (g_nlines > 0 && g_lines[g_nlines - 1].text[0] != '\0' &&
        g_lines[g_nlines - 1].style != ST_HR) {
        push_line("", ST_NORMAL, 0, -1);
    }
}

static int decode_entity(const char *s, char *out)
{
    if (strncmp(s, "&amp;", 5) == 0)  { *out = '&';  return 5; }
    if (strncmp(s, "&lt;", 4) == 0)   { *out = '<';  return 4; }
    if (strncmp(s, "&gt;", 4) == 0)   { *out = '>';  return 4; }
    if (strncmp(s, "&quot;", 6) == 0) { *out = '"';  return 6; }
    if (strncmp(s, "&nbsp;", 6) == 0) { *out = ' ';  return 6; }
    if (strncmp(s, "&#39;", 5) == 0)  { *out = '\''; return 5; }
    if (strncmp(s, "&apos;", 6) == 0) { *out = '\''; return 6; }
    *out = '&';
    return 1;
}

static void flush_buf(char *buf, int *blen, uint8_t style, uint8_t indent, int16_t link_idx)
{
    if (*blen <= 0) return;
    while (*blen > 0 && buf[*blen - 1] == ' ' && style != ST_PRE)
        (*blen)--;
    buf[*blen] = '\0';
    if (*blen > 0)
        push_line(buf, style, indent, link_idx);
    *blen = 0;
}

static void append_char_wrapped(char *buf, int *blen, int max_cols, char c,
                                uint8_t style, uint8_t indent, int16_t link_idx)
{
    if (max_cols < 20) max_cols = 20;
    if (max_cols >= LINE_CHARS) max_cols = LINE_CHARS - 1;
    if (*blen >= max_cols) {
        int cut = *blen;
        if (style != ST_PRE) {
            int k = *blen - 1;
            while (k > 8 && buf[k] != ' ')
                k--;
            if (buf[k] == ' ')
                cut = k;
        }
        char saved[LINE_CHARS];
        int rem = *blen - cut;
        if (cut < *blen && buf[cut] == ' ') {
            memcpy(saved, buf + cut + 1, (size_t)(rem - 1));
            rem--;
        } else {
            memcpy(saved, buf + cut, (size_t)rem);
        }
        buf[cut] = '\0';
        push_line(buf, style, indent, link_idx);
        memcpy(buf, saved, (size_t)rem);
        *blen = rem;
    }
    buf[(*blen)++] = c;
    buf[*blen] = '\0';
}

static void layout_html(const char *html, int view_w)
{
    int max_cols = (view_w - PAD_X * 2) / UI_CHAR_W;
    if (max_cols < 24) max_cols = 24;
    if (max_cols >= LINE_CHARS) max_cols = LINE_CHARS - 1;

    g_nlines = 0;
    g_nlinks = 0;
    strcpy(g_title, "MiniOS Web");

    char cur[LINE_CHARS];
    int clen = 0;
    uint8_t style = ST_NORMAL;
    uint8_t indent = 0;
    int16_t cur_link = -1;
    int in_skip = 0; /* 1=script, 2=style */
    int in_title = 0;
    int tpos = 0;
    int in_pre = 0;
    int last_space = 1;

    const char *p = html;
    while (*p) {
        if (*p == '<') {
            /* HTML comment <!-- ... --> */
            if (strncmp(p, "<!--", 4) == 0) {
                const char *end = strstr(p + 4, "-->");
                if (end) p = end + 3;
                else break;
                continue;
            }
            const char *q = p + 1;
            int closing = 0;
            if (*q == '/') { closing = 1; q++; }
            char tag[16];
            int tl = 0;
            while (*q && *q != '>' && *q != ' ' && *q != '\t' && *q != '\r' && *q != '\n' && *q != '/') {
                if (tl < 15) tag[tl++] = to_lower_ch(*q);
                q++;
            }
            tag[tl] = '\0';
            const char *gt = strchr(q, '>');
            if (!gt) break;

            if (in_skip) {
                if (closing && ((in_skip == 1 && strcmp(tag, "script") == 0) ||
                                (in_skip == 2 && strcmp(tag, "style") == 0))) {
                    in_skip = 0;
                }
                p = gt + 1;
                continue;
            }

            if (!closing && strcmp(tag, "script") == 0) {
                in_skip = 1;
            } else if (!closing && strcmp(tag, "style") == 0) {
                in_skip = 2;
            } else if (strcmp(tag, "title") == 0) {
                if (!closing) { in_title = 1; tpos = 0; g_title[0] = '\0'; }
                else { in_title = 0; if (!g_title[0]) strcpy(g_title, "MiniOS Web"); }
            } else if (strcmp(tag, "h1") == 0 || strcmp(tag, "h2") == 0 || strcmp(tag, "h3") == 0) {
                flush_buf(cur, &clen, style, indent, cur_link);
                if (!closing) {
                    push_blank_if_needed();
                    style = (tag[1] == '1') ? ST_H1 : ((tag[1] == '2') ? ST_H2 : ST_H3);
                    indent = 0;
                } else {
                    style = ST_NORMAL;
                    push_blank_if_needed();
                }
                last_space = 1;
            } else if (strcmp(tag, "p") == 0 || strcmp(tag, "div") == 0 || strcmp(tag, "tr") == 0) {
                flush_buf(cur, &clen, style, indent, cur_link);
                if (strcmp(tag, "p") == 0) push_blank_if_needed();
                indent = 0;
                last_space = 1;
            } else if (strcmp(tag, "br") == 0) {
                if (clen > 0) flush_buf(cur, &clen, style, indent, cur_link);
                else push_line("", style, indent, -1);
                last_space = 1;
            } else if (strcmp(tag, "hr") == 0) {
                flush_buf(cur, &clen, style, indent, cur_link);
                push_line("", ST_HR, 0, -1);
                last_space = 1;
            } else if (strcmp(tag, "li") == 0) {
                flush_buf(cur, &clen, style, indent, cur_link);
                if (!closing) {
                    indent = 2;
                    cur[0] = '*'; cur[1] = ' '; cur[2] = '\0';
                    clen = 2;
                    last_space = 1;
                } else {
                    indent = 0;
                }
            } else if (strcmp(tag, "pre") == 0) {
                flush_buf(cur, &clen, style, indent, cur_link);
                if (!closing) {
                    push_blank_if_needed();
                    in_pre = 1;
                    style = ST_PRE;
                    indent = 1;
                } else {
                    in_pre = 0;
                    style = ST_NORMAL;
                    indent = 0;
                    push_blank_if_needed();
                }
                last_space = 1;
            } else if (strcmp(tag, "a") == 0) {
                if (!closing) {
                    flush_buf(cur, &clen, style, indent, cur_link);
                    const char *attr = q;
                    int found_idx = -1;
                    while (attr < gt) {
                        while (attr < gt && (*attr == ' ' || *attr == '\t' || *attr == '\r' || *attr == '\n'))
                            attr++;
                        if (ci_starts(attr, "href=")) {
                            attr += 5;
                            char quote = 0;
                            if (attr < gt && (*attr == '"' || *attr == '\'')) {
                                quote = *attr++;
                            }
                            if (g_nlinks < MAX_LINKS) {
                                int hl = 0;
                                while (attr < gt && hl < 191) {
                                    if (quote ? (*attr == quote) : (*attr == ' ' || *attr == '\t' || *attr == '>'))
                                        break;
                                    g_links[g_nlinks].href[hl++] = *attr++;
                                }
                                g_links[g_nlinks].href[hl] = '\0';
                                if (hl > 0)
                                    found_idx = g_nlinks++;
                            }
                            break;
                        }
                        while (attr < gt && *attr != ' ' && *attr != '\t' && *attr != '\r' && *attr != '\n')
                            attr++;
                    }
                    if (found_idx >= 0) {
                        cur_link = (int16_t)found_idx;
                        style = ST_LINK;
                    }
                } else {
                    flush_buf(cur, &clen, style, indent, cur_link);
                    cur_link = -1;
                    style = in_pre ? ST_PRE : ST_NORMAL;
                }
                last_space = 1;
            }
            p = gt + 1;
            continue;
        }

        if (in_skip) { p++; continue; }

        char ch;
        if (*p == '&') {
            p += decode_entity(p, &ch);
        } else {
            ch = *p++;
        }

        if (in_title) {
            if (ch == '\r' || ch == '\n' || ch == '\t') ch = ' ';
            if (tpos < (int)sizeof(g_title) - 1 && (unsigned char)ch >= 32u) {
                g_title[tpos++] = ch;
                g_title[tpos] = '\0';
            }
            continue;
        }

        if (in_pre) {
            if (ch == '\r') continue;
            if (ch == '\n') {
                flush_buf(cur, &clen, ST_PRE, indent, cur_link);
                continue;
            }
            if ((unsigned char)ch < 32u) ch = ' ';
            append_char_wrapped(cur, &clen, max_cols - indent, ch, ST_PRE, indent, cur_link);
            continue;
        }

        if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!last_space && clen > 0) {
                append_char_wrapped(cur, &clen, max_cols - indent, ' ', style, indent, cur_link);
                last_space = 1;
            }
            continue;
        }
        if ((unsigned char)ch < 32u) continue;
        append_char_wrapped(cur, &clen, max_cols - indent, ch, style, indent, cur_link);
        last_space = 0;
    }

    flush_buf(cur, &clen, style, indent, cur_link);
    if (g_nlines == 0)
        push_line("(empty document)", ST_NORMAL, 0, -1);
}

static void paint_loading_status(const char *url)
{
    int sy = g_win_h - STATUS_H;
    if (sy < MENU_H + NAV_H) return;
    minios_canvas_rect(0, sy, g_win_w, 1, ui_bdr());
    minios_canvas_rect(0, sy + 1, g_win_w, STATUS_H - 1, ui_surf());
    char lbuf[160];
    snprintf(lbuf, sizeof(lbuf), "Loading %s...", url);
    ui_label_sec(8, sy + 6, lbuf, g_win_w - 16);
    minios_canvas_present();
}

static int decode_chunked_inplace(char *buf, int len)
{
    int r = 0, w = 0;
    while (r < len) {
        while (r < len && (buf[r] == '\r' || buf[r] == '\n' || buf[r] == ' '))
            r++;
        /* Unsigned, and bounded by digit count: a signed accumulator shifts
         * into the sign bit after seven hex digits, which a long chunk-size
         * line would turn negative and then "clamp" to a nonsense length. */
        unsigned int csz = 0u;
        int any = 0;
        int digits = 0;
        while (r < len) {
            char c = buf[r];
            int d = -1;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = 10 + (c - 'a');
            else if (c >= 'A' && c <= 'F') d = 10 + (c - 'A');
            else break;
            if (++digits > 8) {
                /* Reject an oversized chunk header but never leave the
                 * caller's buffer without its NUL terminator. */
                buf[w] = '\0';
                return w;
            }
            csz = (csz << 4) | (unsigned int)d;
            any = 1;
            r++;
        }
        if (!any) break;
        while (r < len && buf[r] != '\n') r++;
        if (r < len && buf[r] == '\n') r++;
        if (csz == 0u) break;
        if (csz > (unsigned int)(len - r)) csz = (unsigned int)(len - r);
        if (w != r) memmove(buf + w, buf + r, (size_t)csz);
        w += csz;
        r += csz;
    }
    buf[w] = '\0';
    return w;
}

static int header_is_chunked(const char *hdr, int hend)
{
    const char *p = hdr;
    while (p < hdr + hend) {
        if (ci_starts(p, "Transfer-Encoding:")) {
            const char *nl = strchr(p, '\n');
            const char *end = (nl && nl < hdr + hend) ? nl : (hdr + hend);
            for (const char *q = p + 18; q + 7 <= end; q++) {
                if (ci_starts(q, "chunked"))
                    return 1;
            }
        }
        const char *nl = strchr(p, '\n');
        if (!nl) break;
        p = nl + 1;
    }
    return 0;
}

static int find_header_end(const char *buf, int len)
{
    for (int i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' &&
            buf[i + 2] == '\r' && buf[i + 3] == '\n')
            return i + 4;
    }
    return -1;
}

static int fetch_http_once(const char *url, char *redir_out, size_t redir_cap)
{
    char host[128];
    char path[192];
    uint16_t port = 80u;
    uint32_t dst_ip = 0u;
    struct minios_tcp_req req;
    uint32_t h;
    int req_len;
    int total = 0;

    redir_out[0] = '\0';
    /* Plain HTTP only: catch https here so a typed URL or an <a href> reports
     * the real reason instead of falling through to the parser and printing
     * "Bad URL". */
    if (ci_starts(url, "https://")) {
        snprintf(g_status, sizeof(g_status), "https not supported: %.180s", url);
        return -1;
    }
    if (parse_http_url(url, host, sizeof(host), &port, path, sizeof(path)) != 0) {
        snprintf(g_status, sizeof(g_status), "Bad URL: %s", url);
        return -1;
    }
    snprintf(g_cur_host, sizeof(g_cur_host), "%s", host);
    g_cur_port = port;
    snprintf(g_cur_path, sizeof(g_cur_path), "%s", path);

    if (resolve_host(host, &dst_ip) != 0) {
        snprintf(g_status, sizeof(g_status), "DNS failed: %s", host);
        return -1;
    }

    memset(&req, 0, sizeof(req));
    req.dst_ip = dst_ip;
    req.dst_port = port;
    req.timeout_ms = 5000u;
    h = sys_net3(MINIOS_NET_OP_TCP_CONNECT, (uint32_t)&req, 0u);
    if (h == 0xFFFFFFFFu) {
        snprintf(g_status, sizeof(g_status), "TCP connect failed: %s:%u", host, (unsigned)port);
        return -1;
    }

    /* Host must carry the port when it is not the default, or a virtual host
     * reached on :8080 is told to look up the wrong name. */
    if (port == 80u)
        req_len = snprintf(g_http_req, sizeof(g_http_req),
                           "GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n"
                           "User-Agent: MiniOS-Web/2.0\r\n\r\n",
                           path, host);
    else
        req_len = snprintf(g_http_req, sizeof(g_http_req),
                           "GET %s HTTP/1.1\r\nHost: %s:%u\r\nConnection: close\r\n"
                           "User-Agent: MiniOS-Web/2.0\r\n\r\n",
                           path, host, (unsigned)port);
    if (req_len < 0 || (size_t)req_len >= sizeof(g_http_req)) {
        (void)sys_net3(MINIOS_NET_OP_TCP_CLOSE, h, 0u);
        strcpy(g_status, "Request too long");
        return -1;
    }
    memset(&req, 0, sizeof(req));
    req.handle = (uint16_t)h;
    req.buf_ptr = (uint32_t)g_http_req;
    req.len = (uint32_t)req_len;
    req.timeout_ms = 5000u;
    if (sys_net3(MINIOS_NET_OP_TCP_SEND, (uint32_t)&req, 0u) == 0xFFFFFFFFu) {
        (void)sys_net3(MINIOS_NET_OP_TCP_CLOSE, h, 0u);
        strcpy(g_status, "TCP send failed");
        return -1;
    }

    while (total < RAW_MAX) {
        uint32_t want = (uint32_t)(RAW_MAX - total);
        if (want > (uint32_t)sizeof(g_http_rx))
            want = (uint32_t)sizeof(g_http_rx);
        memset(&req, 0, sizeof(req));
        req.handle = (uint16_t)h;
        req.buf_ptr = (uint32_t)g_http_rx;
        req.len = want;
        req.timeout_ms = 5000u;
        uint32_t n = sys_net3(MINIOS_NET_OP_TCP_RECV, (uint32_t)&req, 0u);
        if (n == 0u || n == 0xFFFFFFFFu)
            break;
        memcpy(g_raw + total, g_http_rx, (size_t)n);
        total += (int)n;
    }
    (void)sys_net3(MINIOS_NET_OP_TCP_CLOSE, h, 0u);
    g_raw[total] = '\0';

    int hend = find_header_end(g_raw, total);
    if (hend < 0) {
        strcpy(g_status, "Invalid HTTP response");
        return -1;
    }

    /* Extract status line and optional Location redirect */
    char sline[96];
    int sl = 0;
    while (sl < hend && sl < 95 && g_raw[sl] != '\r' && g_raw[sl] != '\n') {
        sline[sl] = g_raw[sl];
        sl++;
    }
    sline[sl] = '\0';

    if (strstr(sline, " 301") || strstr(sline, " 302") || strstr(sline, " 303") ||
        strstr(sline, " 307") || strstr(sline, " 308")) {
        const char *lp = g_raw;
        while (lp < g_raw + hend) {
            if (ci_starts(lp, "Location:")) {
                lp += 9;
                while (*lp == ' ' || *lp == '\t') lp++;
                size_t k = 0u;
                while (lp < g_raw + hend && *lp != '\r' && *lp != '\n' && k + 1u < redir_cap)
                    redir_out[k++] = *lp++;
                redir_out[k] = '\0';
                return 1;
            }
            const char *nl = strchr(lp, '\n');
            if (!nl) break;
            lp = nl + 1;
        }
    }

    int is_chunked = header_is_chunked(g_raw, hend);
    int blen = total - hend;
    memmove(g_raw, g_raw + hend, (size_t)blen);
    g_raw[blen] = '\0';
    if (is_chunked)
        blen = decode_chunked_inplace(g_raw, blen);
    snprintf(g_status, sizeof(g_status), "%s (%d B)", sline, blen);
    return 0;
}

static void load_url(const char *url, int view_w, int push_hist)
{
    if (!url || !url[0]) return;
    if (push_hist) g_fwd_n = 0;
    if (push_hist && g_cur_url[0] && strcmp(g_cur_url, url) != 0) {
        if (g_hist_n < MAX_HIST) {
            snprintf(g_hist[g_hist_n++], sizeof(g_hist[0]), "%s", g_cur_url);
        } else {
            for (int i = 1; i < MAX_HIST; i++)
                memcpy(g_hist[i - 1], g_hist[i], sizeof(g_hist[0]));
            snprintf(g_hist[MAX_HIST - 1], sizeof(g_hist[0]), "%s", g_cur_url);
        }
    }

    snprintf(g_cur_url, sizeof(g_cur_url), "%s", url);
    snprintf(g_url_bar, sizeof(g_url_bar), "%s", url);
    g_scroll = 0;
    g_hov_link = -1;

    if (ci_eq(url, "about:home")) {
        g_cur_host[0] = '\0';
        snprintf(g_raw, sizeof(g_raw), "%s", k_home_html);
        strcpy(g_status, "Built-in Home Page");
    } else if (ci_eq(url, "about:help")) {
        g_cur_host[0] = '\0';
        snprintf(g_raw, sizeof(g_raw), "%s", k_help_html);
        strcpy(g_status, "Built-in Help Page");
    } else if (url[0] && url[1] == ':') {
        /* Local file path (e.g. D:/PAGE.HTM) */
        g_cur_host[0] = '\0';
        FILE *fp = fopen(url, "rb");
        if (!fp) {
            snprintf(g_raw, sizeof(g_raw),
                     "<html><head><title>File Not Found</title></head><body>"
                     "<h1>Cannot open file</h1><p>%s</p></body></html>", url);
            snprintf(g_status, sizeof(g_status), "Failed to open %s", url);
        } else {
            size_t n = fread(g_raw, 1, RAW_MAX, fp);
            fclose(fp);
            g_raw[n] = '\0';
            snprintf(g_status, sizeof(g_status), "Loaded local file (%u B)", (unsigned)n);
        }
    } else {
        paint_loading_status(url);
        char cur[256];
        char redir[256];
        snprintf(cur, sizeof(cur), "%s", url);
        int ok = -1;
        int redirects = 0;
        for (int hops = 0; hops < 3; hops++) {
            int rc = fetch_http_once(cur, redir, sizeof(redir));
            if (rc == 0) {
                ok = 0;
                break;
            }
            if (rc == 1 && redir[0]) {
                redirects++;
                resolve_href(redir, cur, sizeof(cur));
                if (ci_starts(cur, "https://")) {
                    /* This build speaks plain HTTP only.  Say so, instead of
                     * handing the https:// URL to the parser as if the scheme
                     * were a host name and reporting "Bad URL". */
                    snprintf(g_status, sizeof(g_status),
                             "https not supported: %.180s", cur);
                    ok = -1;
                    break;
                }
                snprintf(g_cur_url, sizeof(g_cur_url), "%s", cur);
                snprintf(g_url_bar, sizeof(g_url_bar), "%s", cur);
                continue;
            }
            break;
        }
        if (ok != 0 && redirects >= 3 && !ci_starts(cur, "https://")) {
            /* The loop ran out of hops while still being redirected; do not
             * leave the previous page's status text in the status bar. */
            snprintf(g_status, sizeof(g_status), "Too many redirects");
        }
        if (ok != 0) {
            snprintf(g_raw, sizeof(g_raw),
                     "<html><head><title>Load Error</title></head><body>"
                     "<h1>Page Load Error</h1><p>%s</p>"
                     "<p>URL: %s</p>"
                     "<a href=\"about:home\">Return to Home</a></body></html>",
                     g_status, cur);
        }
    }

    layout_html(g_raw, view_w);
    minios_canvas_set_title(g_title);
}

int main(int argc, char **argv)
{
    if (minios_canvas_open("MiniOS Web") < 0)
        return 1;
    minios_canvas_config(600, 400, 360, 240, 0);
    minios_canvas_batch(1);
    minios_canvas_capture(1);

    UiCtx ui;
    ui_ctx_init(&ui);
    int last_w = ui.w > 0 ? ui.w : 600;
    const char *start_url = (argc >= 2 && argv[1] && argv[1][0]) ? argv[1] : "about:home";
    load_url(start_url, last_w - SB_W, 0);

    while (!ui.closed) {
        struct minios_canvas_event ev;
        int got = 0;
        while (minios_canvas_event(&ev)) {
            ui_ctx_event(&ui, &ev);
            got = 1;
        }
        if (!got && !ui.dirty) {
            minios_canvas_wait(100u);
            continue;
        }

        ui_ctx_begin_frame(&ui);
        int w = ui.w;
        int h = ui.h;
        g_win_w = w;
        g_win_h = h;
        (void)ui_theme_sync();
        if (w != last_w && w > 200) {
            last_w = w;
            layout_html(g_raw, w - SB_W);
        }

        /* 0. Top Menu Bar */
        static const char *const k_wmenus[3] = { "File", "History", "Bookmarks" };
        int menu_xs[3] = { 0, 0, 0 };
        int open_menu = ui_menubar(&ui, 500, 0, 0, w, MENU_H, k_wmenus, 3, menu_xs);

        /* 1. Top Navigation Bar */
        ui_toolbar(0, MENU_H, w, NAV_H);
        int nav_y = MENU_H + 5;
        if (ui_tool_btn(&ui, 10, 6, nav_y, 44, 22, "Back", 0)) {
            if (g_hist_n > 0) {
                if (g_fwd_n < MAX_HIST)
                    snprintf(g_fwd[g_fwd_n++], sizeof(g_fwd[0]), "%s", g_cur_url);
                char prev[256];
                snprintf(prev, sizeof(prev), "%s", g_hist[--g_hist_n]);
                load_url(prev, w - SB_W, 0);
                ui.dirty = 1;
            }
        }
        if (ui_tool_btn(&ui, 16, 53, nav_y, 36, 22, "Fwd", 0)) {
            if (g_fwd_n > 0) {
                if (g_hist_n < MAX_HIST)
                    snprintf(g_hist[g_hist_n++], sizeof(g_hist[0]), "%s", g_cur_url);
                char nxt[256];
                snprintf(nxt, sizeof(nxt), "%s", g_fwd[--g_fwd_n]);
                load_url(nxt, w - SB_W, 0);
                ui.dirty = 1;
            }
        }
        if (ui_tool_btn(&ui, 11, 92, nav_y, 52, 22, "Reload", 0)) {
            char cur[256];
            snprintf(cur, sizeof(cur), "%s", g_cur_url);
            load_url(cur, w - SB_W, 0);
            ui.dirty = 1;
        }
        if (ui_tool_btn(&ui, 12, 147, nav_y, 44, 22, "Home", 0)) {
            load_url("about:home", w - SB_W, 1);
            ui.dirty = 1;
        }
        int url_w = w - 241;
        if (url_w < 80) url_w = 80;
        int tb_res = ui_textbox(&ui, 13, 195, nav_y, url_w, 22,
                                g_url_bar, (int)sizeof(g_url_bar), "http://...");
        if (tb_res == 1 || ui_tool_btn(&ui, 14, w - 42, nav_y, 36, 22, "Go", 0)) {
            char next[256];
            snprintf(next, sizeof(next), "%s", g_url_bar);
            ui.focus_id = 0;
            load_url(next, w - SB_W, 1);
            ui.dirty = 1;
        }

        /* 2. Document Viewport */
        int vy = MENU_H + NAV_H;
        int vh = h - MENU_H - NAV_H - STATUS_H;
        if (vh < 32) vh = 32;
        int vw = w - SB_W;
        if (vw < 80) vw = 80;
        int vis_lines = (vh - PAD_Y * 2) / LINE_H;
        if (vis_lines < 1) vis_lines = 1;

        /* Keyboard navigation when URL textbox is not focused */
        if (ui.key != 0) {
            int k = ui.key;
            if (k == 17) { /* Ctrl+Q */
                ui.closed = 1;
            } else if (ui.focus_id != 13) {
                if (k == MINIOS_KEY_UP && g_scroll > 0) {
                    g_scroll--;
                    ui.dirty = 1;
                } else if (k == MINIOS_KEY_DOWN && g_scroll + vis_lines < g_nlines) {
                    g_scroll++;
                    ui.dirty = 1;
                } else if (k == MINIOS_KEY_PGUP) {
                    g_scroll -= vis_lines;
                    if (g_scroll < 0) g_scroll = 0;
                    ui.dirty = 1;
                } else if (k == MINIOS_KEY_PGDN) {
                    g_scroll += vis_lines;
                    if (g_scroll > g_nlines - vis_lines) g_scroll = g_nlines - vis_lines;
                    if (g_scroll < 0) g_scroll = 0;
                    ui.dirty = 1;
                } else if (k == MINIOS_KEY_F5) {
                    char cur[256];
                    snprintf(cur, sizeof(cur), "%s", g_cur_url);
                    load_url(cur, w - SB_W, 0);
                    ui.dirty = 1;
                }
            }
        }

        if (ui_scrollbar_v(&ui, 15, vw, vy, vh, g_nlines, vis_lines, &g_scroll))
            ui.dirty = 1;

        /* Paper background */
        minios_canvas_rect(0, vy, vw, vh, 0x01FFFFFFu);

        int new_hov = -1;
        int click_link = -1;
        int max_row = g_scroll + vis_lines;
        if (max_row > g_nlines) max_row = g_nlines;

        for (int i = g_scroll; i < max_row; i++) {
            const struct web_line *ln = &g_lines[i];
            int ry = vy + PAD_Y + (i - g_scroll) * LINE_H;
            int rx = PAD_X + (int)ln->indent * UI_CHAR_W;

            if (ln->style == ST_HR) {
                minios_canvas_rect(PAD_X, ry + 7, vw - PAD_X * 2, 1, 0x01CBD5E1u);
                continue;
            }
            if (ln->style == ST_PRE) {
                minios_canvas_rect(PAD_X - 4, ry - 1, vw - PAD_X * 2 + 8, LINE_H, 0x01F1F5F9u);
            }
            if (ln->style == ST_H1) {
                minios_canvas_rect(PAD_X, ry + 13, vw - PAD_X * 2, 1, 0x01E2E8F0u);
            }

            uint32_t fg = 0x01111827u;
            if (ln->style == ST_H1) fg = 0x010F172Au;
            else if (ln->style == ST_H2) fg = 0x011E3A8Au;
            else if (ln->style == ST_H3) fg = 0x01334155u;
            else if (ln->style == ST_PRE) fg = 0x011F2937u;
            else if (ln->style == ST_LINK) fg = 0x011D4ED8u;

            if (ln->link_idx >= 0 && ln->link_idx < g_nlinks) {
                int lw = (int)strlen(ln->text) * UI_CHAR_W;
                if (lw < 24) lw = 24;
                /* Hyperlink hit-testing is done by hand here, so it needs the
                 * same gate ui_kit's widgets apply: with a dropdown or modal
                 * open, a click belongs to that, not to the page underneath. */
                int can_click = ui_ctx_can_interact(&ui, 0);
                int hit = can_click && ui_hit(ui.mx, ui.my, rx, ry, lw, LINE_H);
                if (hit) {
                    new_hov = ln->link_idx;
                    fg = 0x012563EBu;
                    minios_canvas_rect(rx - 2, ry - 1, lw + 4, LINE_H, 0x01EFF6FFu);
                    if (ui.mouse_pressed)
                        click_link = ln->link_idx;
                }
                minios_canvas_text(rx, ry + 2, ln->text, fg);
                minios_canvas_rect(rx, ry + 12, lw, 1, fg);
            } else {
                minios_canvas_text(rx, ry + 2, ln->text, fg);
                if (ln->style == ST_H1 || ln->style == ST_H2)
                    minios_canvas_text(rx + 1, ry + 2, ln->text, fg); /* faux bold */
            }
        }
        g_hov_link = new_hov;

        if (click_link >= 0 && click_link < g_nlinks) {
            char target[256];
            resolve_href(g_links[click_link].href, target, sizeof(target));
            load_url(target, w - SB_W, 1);
            ui.dirty = 1;
        }

        /* 3. Bottom Status Bar */
        int sy = h - STATUS_H;
        minios_canvas_rect(0, sy, w, 1, ui_bdr());
        minios_canvas_rect(0, sy + 1, w, STATUS_H - 1, ui_surf());
        char sbuf[160];
        if (g_hov_link >= 0 && g_hov_link < g_nlinks) {
            snprintf(sbuf, sizeof(sbuf), "Link: %s", g_links[g_hov_link].href);
        } else {
            snprintf(sbuf, sizeof(sbuf), "%s", g_status);
        }
        ui_label_sec(8, sy + 6, sbuf, w - 130);
        char pinfo[32];
        snprintf(pinfo, sizeof(pinfo), "L%d/%d", g_scroll + 1, g_nlines);
        ui_label_sec(w - 76, sy + 6, pinfo, 70);

        if (open_menu == 0) {
            static const char *const fitems[4] = { "Reload\tF5", "Home", "---", "Exit\tCtrl+Q" };
            int mi = ui_menu_popup(&ui, 500, menu_xs[0], MENU_H, 160, fitems, 4);
            if (mi == 0) {
                char cur[256];
                snprintf(cur, sizeof(cur), "%s", g_cur_url);
                load_url(cur, w - SB_W, 0);
                ui.dirty = 1;
            } else if (mi == 1) {
                load_url("about:home", w - SB_W, 1);
                ui.dirty = 1;
            } else if (mi == 3) {
                ui.closed = 1;
            }
        } else if (open_menu == 1) {
            const char *hitems[2] = {
                g_hist_n > 0 ? "Back" : "! Back",
                g_fwd_n > 0 ? "Forward" : "! Forward"
            };
            int mi = ui_menu_popup(&ui, 501, menu_xs[1], MENU_H, 128, hitems, 2);
            if (mi == 0 && g_hist_n > 0) {
                if (g_fwd_n < MAX_HIST)
                    snprintf(g_fwd[g_fwd_n++], sizeof(g_fwd[0]), "%s", g_cur_url);
                char prev[256];
                snprintf(prev, sizeof(prev), "%s", g_hist[--g_hist_n]);
                load_url(prev, w - SB_W, 0);
                ui.dirty = 1;
            } else if (mi == 1 && g_fwd_n > 0) {
                if (g_hist_n < MAX_HIST)
                    snprintf(g_hist[g_hist_n++], sizeof(g_hist[0]), "%s", g_cur_url);
                char nxt[256];
                snprintf(nxt, sizeof(nxt), "%s", g_fwd[--g_fwd_n]);
                load_url(nxt, w - SB_W, 0);
                ui.dirty = 1;
            }
        } else if (open_menu == 2) {
            static const char *const bitems[3] = {
                "Home (about:home)", "example.com", "info.cern.ch"
            };
            int mi = ui_menu_popup(&ui, 502, menu_xs[2], MENU_H, 176, bitems, 3);
            if (mi == 0) { load_url("about:home", w - SB_W, 1); ui.dirty = 1; }
            else if (mi == 1) { load_url("http://example.com/", w - SB_W, 1); ui.dirty = 1; }
            else if (mi == 2) { load_url("http://info.cern.ch/", w - SB_W, 1); ui.dirty = 1; }
        }

        ui_ctx_end_frame(&ui);
    }

    minios_canvas_close();
    return 0;
}
