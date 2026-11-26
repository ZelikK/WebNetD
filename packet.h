#pragma once

#include <string>
#include <vector>


// Network protocol types used by the simple simulator.
// These represent high-level packet categories handled by the nodes.
enum class Protocol {
    ARP_REQUEST, ARP_REPLY,
    ICMP,
    DHCP_DISCOVER, DHCP_OFFER, DHCP_REQUEST, DHCP_ACK,
    DNS_REQUEST, DNS_REPLY
};

// Simple in-memory representation of a network packet used by the simulator.
// Fields are intentionally minimal and represent L2/L3/L4-ish information
// sufficient for demonstration: source/destination IP and MAC, protocol
// type, optional payload and a TTL counter.
struct Packet {
    std::string sourceIp;
    std::string destIp;
    std::string sourceMac;
    std::string destMac;
    Protocol type;
    std::string payload;
    int ttl = 64;
};
