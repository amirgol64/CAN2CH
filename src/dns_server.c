#include "dns_server.h"

#include <ctype.h>
#include <string.h>

#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

/*
 * A minimal DNS responder for the access point. The access point's DHCP
 * server tells clients to use 192.168.4.1 for DNS, so clients that do not
 * use mDNS (Android, most notably) send their lookups here. The gateway's
 * own names are answered with the address of the interface the question
 * came in on. Every other name gets NXDOMAIN at once: there is no upstream
 * to ask, and a quick answer beats a time-out.
 */

#define DNS_PORT 53
#define DNS_MAX_PACKET 512
#define DNS_TTL_S 60

#define TYPE_A 1
#define TYPE_ANY 255
#define CLASS_IN 1
#define RCODE_NXDOMAIN 3

static const char *TAG = "dns";
static esp_netif_t *s_ap;
static esp_netif_t *s_sta;
static const char *s_host;

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

/*
 * Read the question name at `p` into `name` as dotted lower-case text.
 * Returns the length of the encoded name, or 0 if it is malformed (queries
 * never use compression, so a pointer is malformed too).
 */
static size_t read_qname(const uint8_t *p, size_t avail, char *name, size_t name_size)
{
    size_t in = 0, out = 0;
    for (;;) {
        if (in >= avail) {
            return 0;
        }
        uint8_t len = p[in++];
        if (len == 0) {
            break;
        }
        if (len > 63 || in + len > avail || out + len + 2 > name_size) {
            return 0;
        }
        if (out) {
            name[out++] = '.';
        }
        for (uint8_t i = 0; i < len; i++) {
            name[out++] = (char)tolower(p[in++]);
        }
    }
    name[out] = '\0';
    return in;
}

/* The host name alone ("cangw") or with ".local". */
static bool is_own_name(const char *name)
{
    size_t n = strlen(s_host);
    return strncmp(name, s_host, n) == 0 && (name[n] == '\0' || strcmp(name + n, ".local") == 0);
}

/* Address of the interface whose subnet holds `src`, else the access point's. */
static uint32_t answer_addr(uint32_t src)
{
    esp_netif_ip_info_t ap = {0}, sta = {0};
    esp_netif_get_ip_info(s_ap, &ap);
    if (s_sta && esp_netif_get_ip_info(s_sta, &sta) == ESP_OK && sta.ip.addr &&
        (src & sta.netmask.addr) == (sta.ip.addr & sta.netmask.addr)) {
        return sta.ip.addr;
    }
    return ap.ip.addr;
}

/* Build the answer in place. Returns its length, or 0 to stay silent. */
static size_t handle(uint8_t *pkt, size_t len, uint32_t src)
{
    if (len < 12) {
        return 0;
    }
    uint16_t flags = rd16(pkt + 2);
    if ((flags & 0x8000) || (flags & 0x7800) || rd16(pkt + 4) != 1) {
        return 0; /* a response, not a standard query, or not one question */
    }
    char name[256];
    size_t qlen = read_qname(pkt + 12, len - 12, name, sizeof(name));
    if (qlen == 0 || 12 + qlen + 4 > len) {
        return 0;
    }
    const uint8_t *q = pkt + 12 + qlen;
    uint16_t qtype = rd16(q), qclass = rd16(q + 2);
    size_t end = 12 + qlen + 4; /* drop anything after the question (EDNS) */

    bool own = is_own_name(name);
    bool answer = own && qclass == CLASS_IN && (qtype == TYPE_A || qtype == TYPE_ANY);

    /* QR, AA, the client's RD bit; RA off; NXDOMAIN for foreign names. */
    wr16(pkt + 2, (uint16_t)(0x8400 | (flags & 0x0100) | (own ? 0 : RCODE_NXDOMAIN)));
    wr16(pkt + 6, answer ? 1 : 0); /* answers */
    wr16(pkt + 8, 0);              /* authority */
    wr16(pkt + 10, 0);             /* additional */
    if (!answer) {
        return end; /* own name, other type: no data, but the name exists */
    }
    if (end + 16 > DNS_MAX_PACKET) {
        return 0;
    }
    uint8_t *a = pkt + end;
    wr16(a, 0xC00C); /* name: pointer to the question */
    wr16(a + 2, TYPE_A);
    wr16(a + 4, CLASS_IN);
    wr16(a + 6, 0);
    wr16(a + 8, DNS_TTL_S);
    wr16(a + 10, 4);
    uint32_t ip = answer_addr(src); /* network byte order already */
    memcpy(a + 12, &ip, 4);
    return end + 16;
}

static void dns_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(DNS_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (sock < 0 || bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        ESP_LOGE(TAG, "cannot listen on UDP port %d", DNS_PORT);
        if (sock >= 0) {
            close(sock);
        }
        vTaskDelete(NULL);
        return;
    }
    static uint8_t pkt[DNS_MAX_PACKET];
    for (;;) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        int n = recvfrom(sock, pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &from_len);
        if (n <= 0) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        size_t out = handle(pkt, (size_t)n, from.sin_addr.s_addr);
        if (out) {
            sendto(sock, pkt, out, 0, (struct sockaddr *)&from, from_len);
        }
    }
}

void dns_server_start(esp_netif_t *ap_netif, esp_netif_t *sta_netif, const char *hostname)
{
    s_ap = ap_netif;
    s_sta = sta_netif;
    s_host = hostname;
    xTaskCreatePinnedToCore(dns_task, "dns", 3072, NULL, 2, NULL, 0);
}
