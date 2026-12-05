// SPDX-License-Identifier: MIT
#include "neighbor_hook.h"
#include "lwip/etharp.h"
#include "lwip/ip4.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/prot/ethernet.h"
#include "lwip/prot/iana.h"
#include "lwip/prot/etharp.h"
#include "lwip/prot/ip4.h"
#include <string.h>

/* Runs in lwIP's thread at the start of ip4_input(), before lwIP has checked the header. */
int neighbor_ip4_input(struct pbuf *packet, struct netif *interface)
{
    if ((interface->flags & NETIF_FLAG_ETHARP) == 0 || packet->len < IP_HLEN) {
        return 0;
    }
    const struct ip_hdr *header = packet->payload;
    ip4_addr_t           sender, target;
    ip4_addr_copy(sender, header->src);
    ip4_addr_copy(target, header->dest);
    const ip4_addr_t *own = netif_ip4_addr(interface);
    /* Only a neighbour on the device's own network talking to the device itself. A packet the
     * device sent to its own address comes back without an Ethernet header in front of it. */
    if (IPH_V(header) != 4 || ip4_addr_isany(own) || !ip4_addr_eq(&target, own) ||
        ip4_addr_isany_val(sender) || ip4_addr_eq(&sender, own) || ip4_addr_isbroadcast(&sender, interface) ||
        !ip4_addr_net_eq(&sender, own, netif_ip4_netmask(interface))) {
        return 0;
    }
    struct eth_addr  *known_address;
    const ip4_addr_t *known;
    if (etharp_find_addr(interface, &sender, &known_address, &known) >= 0) {
        return 0;
    }
    /* The Ethernet header lwIP has just stepped over is still in front of the packet. */
    if (pbuf_add_header_force(packet, SIZEOF_ETH_HDR) != 0) {
        return 0;
    }
    struct eth_hdr frame;
    memcpy(&frame, packet->payload, sizeof frame);
    pbuf_remove_header(packet, SIZEOF_ETH_HDR);
    if (frame.type != PP_HTONS(ETHTYPE_IP) || (frame.src.addr[0] & 1) != 0) {
        return 0;
    }
    /* Entered the way lwIP enters every address: as an ARP reply from that sender. A request
     * of the device's own that waits for this address is completed by it. */
    struct pbuf *reply = pbuf_alloc(PBUF_RAW, SIZEOF_ETHARP_HDR, PBUF_RAM);
    if (reply == NULL) {
        return 0;
    }
    struct etharp_hdr *arp = reply->payload;
    arp->hwtype = PP_HTONS(LWIP_IANA_HWTYPE_ETHERNET);
    arp->proto = PP_HTONS(ETHTYPE_IP);
    arp->hwlen = ETH_HWADDR_LEN;
    arp->protolen = sizeof(ip4_addr_t);
    arp->opcode = PP_HTONS(ARP_REPLY);
    memcpy(&arp->shwaddr, &frame.src, ETH_HWADDR_LEN);
    memcpy(&arp->sipaddr, &sender, sizeof sender);
    memcpy(&arp->dhwaddr, interface->hwaddr, ETH_HWADDR_LEN);
    memcpy(&arp->dipaddr, own, sizeof *own);
    etharp_input(reply, interface); /* frees the reply */
    return 0;
}
