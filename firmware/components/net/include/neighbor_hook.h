// SPDX-License-Identifier: MIT
#pragma once

/* Given to lwIP as its hook file (ESP_IDF_LWIP_HOOK_FILENAME) by the main and recovery
 * projects. Declares nothing else: lwIP's own sources include it. */

struct pbuf;
struct netif;

/* Learns the sender's hardware address from an IPv4 packet addressed to this device.
 *
 * lwIP learns addresses only from ARP. After a restart the table is empty, so the first
 * answer to a client waits for the device's own broadcast ARP request. Some home access
 * points do not pass a station's broadcast to their other wireless clients: the request is
 * never answered, and the device stays silent towards a client that still remembers it until
 * that client asks again by itself, which takes minutes. The sender's address is in the frame
 * that brought the packet, so the answer needs no request.
 *
 * Always returns 0: the packet is processed as usual. */
int neighbor_ip4_input(struct pbuf *packet, struct netif *interface);

#define LWIP_HOOK_IP4_INPUT neighbor_ip4_input
