#pragma once

#include "esp_netif.h"

/*
 * Answer DNS lookups of `hostname` and `hostname`.local with the gateway's
 * address, for clients of the access point that do not use mDNS. Other
 * names get NXDOMAIN.
 */
void dns_server_start(esp_netif_t *ap_netif, esp_netif_t *sta_netif, const char *hostname);
