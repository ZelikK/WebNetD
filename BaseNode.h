#pragma once
#include <iostream>
#include <memory>
#include <map>
#include "packet.h"
#include <set>
#include <string>
#include <vector>

class BaseNode;
struct Packet;

// Logical link representing a cable from one node/port to another node/port.
// This is a lightweight description of a physical connection used by the
// simulator to forward packets between nodes.
struct Link {
    std::shared_ptr<BaseNode> fromNode;
    int fromPort;
    std::shared_ptr<BaseNode> toNode;
    int toPort;
};

class BaseNode {
protected:
    std::string name;
    std::string macAddress;
    // Mapping: local port -> Link (cable connection)
    std::map<int, Link> ports;

public:
    BaseNode(std::string n, std::string mac) : name(n), macAddress(mac) {}
    virtual ~BaseNode() = default;

    // Static helper: connect two nodes together by creating reciprocal
    // Link entries on each node's port map. This simulates plugging a cable
    // between two device ports.
    static void connect(std::shared_ptr<BaseNode> nodeA, int portA,
        std::shared_ptr<BaseNode> nodeB, int portB) {

        Link linkAToB{ nodeA, portA, nodeB, portB };
        Link linkBToA{ nodeB, portB, nodeA, portA };

        nodeA->ports[portA] = linkAToB;
        nodeB->ports[portB] = linkBToA;

        std::cout << "[Layer 1] Connected " << nodeA->getName() << " (Port " << portA
            << ") <---> " << nodeB->getName() << " (Port " << portB << ")" << std::endl;
    }

    // Entry point for receiving a packet. Derived classes implement
    // protocol-specific handling according to node behavior (host/switch/router).
    virtual void receivePacket(Packet pkt, int ingressPort) = 0;

    std::string getName() const { return name; }
    std::string getMac() const { return macAddress; }
    virtual std::string getIpAddress() const {
		return "N/A"; // For nodes that don't have an IP (like switches), we return "N/A" to indicate this in the topology display.
    }
};



// Host (end-host) implementation. Hosts can request IPs via DHCP,
// maintain a small ARP cache, and send/receive simple ICMP and DNS/DHCP packets.
class Host : public BaseNode {
private:
    std::string ipAddress = "0.0.0.0";
    std::string gatewayIp = "0.0.0.0";
    std::string dnsServerIp;
    std::map<std::string, std::string> arpCache;

    // sendOut forwards the packet to the peer connected on localPort
    // if such a link exists. This centralizes port forwarding for hosts.
    void sendOut(int localPort, Packet pkt) {
        if (ports.count(localPort)) {
            Link link = ports[localPort];
            link.toNode->receivePacket(pkt, link.toPort);
        }
    }

    bool isSameSubnet(const std::string& ip1, const std::string& ip2) const {
        size_t d1 = ip1.find_last_of('.');
        size_t d2 = ip2.find_last_of('.');
        if (d1 == std::string::npos || d2 == std::string::npos) return false;
        return ip1.substr(0, d1) == ip2.substr(0, d2);
    }

    void executeActualPing(std::string targetIp) {
        // Actual ICMP send helper (keeps call site separation for DNS flow)
        sendPing(targetIp);
    }

public:
    Host(std::string n, std::string mac, std::string dnsServer)
        : BaseNode(n, mac), dnsServerIp(dnsServer) {
    }

    std::string getGatewayIp() const { return gatewayIp; }

    // Initiate DHCP discovery on local port 0.
    void requestIP() {
        std::cout << "\n[" << name << "] Booting up. [DHCP Step 1] Broadcasting DHCP DISCOVER..." << std::endl;
        Packet dhcpDiscover{ "0.0.0.0", "255.255.255.255", macAddress, "FF:FF:FF:FF:FF:FF", Protocol::DHCP_DISCOVER, macAddress };
        sendOut(0, dhcpDiscover);
    }

    // Trigger DNS resolution via configured DNS server, then perform ping.
    void sendPingByDomain(std::string domain) {
        std::cout << "\n[" << name << "] Resolving domain name: " << domain << std::endl;
        Packet dnsReq{ ipAddress, dnsServerIp, macAddress, "FF:FF:FF:FF:FF:FF", Protocol::DNS_REQUEST, domain };
        sendOut(0, dnsReq);
    }

    void sendPing(std::string targetIp) {
        std::cout << "\n[" << name << "] Wants to ping IP: " << targetIp << std::endl;

        std::string nextHopIp = targetIp;
        if (!isSameSubnet(ipAddress, targetIp)) {
            std::cout << "[" << name << "] Target PC is in ANOTHER network. Routing through Gateway: " << gatewayIp << std::endl;
            nextHopIp = gatewayIp;
        }

        if (arpCache.count(nextHopIp)) {
            std::cout << "[" << name << "] MAC for target/gateway found in ARP cache (" << arpCache[nextHopIp] << "). Sending ICMP..." << std::endl;
            Packet icmpPkt{ ipAddress, targetIp, macAddress, arpCache[nextHopIp], Protocol::ICMP, "Ping Request" };
            sendOut(0, icmpPkt);
        }
        else {
            // Unknown MAC: broadcast ARP request on the local network.
            std::cout << "[" << name << "] MAC for target/gateway unknown. Initiating ARP Request for: " << nextHopIp << std::endl;
            Packet arpReq{ ipAddress, nextHopIp, macAddress, "FF:FF:FF:FF:FF:FF", Protocol::ARP_REQUEST, "Who has " + nextHopIp + "?" };
            sendOut(0, arpReq);
        }
    }

    void receivePacket(Packet pkt, int ingressPort) override {
        // Step 2 response: DHCP OFFER -> send Step 3: DHCP REQUEST
        if (pkt.type == Protocol::DHCP_OFFER) {
            // Payload format: "OFFERED_IP,GATEWAY_IP,TARGET_MAC,SERVER_IP"
            size_t firstComma = pkt.payload.find(',');
            size_t secondComma = (firstComma != std::string::npos) ? pkt.payload.find(',', firstComma + 1) : std::string::npos;
            size_t thirdComma = (secondComma != std::string::npos) ? pkt.payload.find(',', secondComma + 1) : std::string::npos;

            std::string offeredIp = (firstComma != std::string::npos) ? pkt.payload.substr(0, firstComma) : "";
            std::string gwIp = (firstComma != std::string::npos && secondComma != std::string::npos)
                ? pkt.payload.substr(firstComma + 1, secondComma - (firstComma + 1)) : "";
            std::string targetMac = (secondComma != std::string::npos)
                ? (thirdComma != std::string::npos ? pkt.payload.substr(secondComma + 1, thirdComma - (secondComma + 1)) : pkt.payload.substr(secondComma + 1))
                : "";
            std::string serverIp = (thirdComma != std::string::npos) ? pkt.payload.substr(thirdComma + 1) : pkt.sourceIp;

            // Ignore offers not addressed to this host's MAC
            if (targetMac != macAddress) {
                return;
            }

            std::cout << "[" << name << "] [DHCP Step 2] Received DHCP OFFER for IP: " << offeredIp
                      << " from Gateway: " << gwIp << " (Server: " << serverIp << ")" << std::endl;

            // Step 3: Broadcast DHCP REQUEST for the offered IP
            std::cout << "[" << name << "] [DHCP Step 3] Broadcasting DHCP REQUEST for IP: " << offeredIp << "..." << std::endl;
            std::string reqData = offeredIp + "," + gwIp + "," + macAddress + "," + serverIp;
            Packet dhcpRequest{ "0.0.0.0", "255.255.255.255", macAddress, "FF:FF:FF:FF:FF:FF", Protocol::DHCP_REQUEST, reqData };
            sendOut(0, dhcpRequest);
            return;
        }

        // Step 4 response: DHCP ACK -> commit assigned IP
        if (pkt.type == Protocol::DHCP_ACK) {
            // Payload format: "ASSIGNED_IP,GATEWAY_IP,TARGET_MAC,SERVER_IP"
            size_t firstComma = pkt.payload.find(',');
            size_t secondComma = (firstComma != std::string::npos) ? pkt.payload.find(',', firstComma + 1) : std::string::npos;
            size_t thirdComma = (secondComma != std::string::npos) ? pkt.payload.find(',', secondComma + 1) : std::string::npos;

            std::string assignedIp = (firstComma != std::string::npos) ? pkt.payload.substr(0, firstComma) : "";
            std::string gwIp = (firstComma != std::string::npos && secondComma != std::string::npos)
                ? pkt.payload.substr(firstComma + 1, secondComma - (firstComma + 1)) : "";
            std::string targetMac = (secondComma != std::string::npos)
                ? (thirdComma != std::string::npos ? pkt.payload.substr(secondComma + 1, thirdComma - (secondComma + 1)) : pkt.payload.substr(secondComma + 1))
                : "";
            std::string serverIp = (thirdComma != std::string::npos) ? pkt.payload.substr(thirdComma + 1) : pkt.sourceIp;

            if (targetMac != macAddress) {
                return;
            }

            ipAddress = assignedIp;
            gatewayIp = gwIp;
            arpCache[gwIp] = pkt.sourceMac;

            std::cout << "[" << name << "] [DHCP Step 4] Received DHCP ACK! DHCP DORA COMPLETE! Assigned IP: "
                      << ipAddress << ", Gateway: " << gatewayIp << std::endl;
            return;
        }

        // Learn the sender's MAC/IP mapping in local ARP cache.
        arpCache[pkt.sourceIp] = pkt.sourceMac;

        if (pkt.type == Protocol::DNS_REPLY) {
            std::string resolvedIp = pkt.payload;
            std::cout << "[" << name << "] DNS Resolved! " << resolvedIp << ". Executing real ping..." << std::endl;
            executeActualPing(resolvedIp);
            return;
        }

        // If an ARP request targets this host, reply with an ARP reply.
        if (pkt.type == Protocol::ARP_REQUEST && pkt.destIp == ipAddress) {
            Packet arpReply{ ipAddress, pkt.sourceIp, macAddress, pkt.sourceMac, Protocol::ARP_REPLY, "I am " + ipAddress };
            sendOut(0, arpReply);
        }
        else if (pkt.type == Protocol::ICMP && pkt.destIp == ipAddress) {
            if (pkt.payload == "Ping Request") {
                std::cout << "[" << name << "] Received ICMP Ping Request from " << pkt.sourceIp << ". Sending Echo Reply...\n";
                std::string nextHop = isSameSubnet(ipAddress, pkt.sourceIp) ? pkt.sourceIp : gatewayIp;
                std::string dMac = arpCache.count(nextHop) ? arpCache[nextHop] : "FF:FF:FF:FF:FF:FF";
                Packet reply{ ipAddress, pkt.sourceIp, macAddress, dMac, Protocol::ICMP, "Ping Reply" };
                sendOut(0, reply);
            } else {
                std::cout << "[" << name << "] SUCCESS! Received ICMP Response from " << pkt.sourceIp << "!" << std::endl;
            }
        }
    }

    std::string getIpAddress() const override {
        return ipAddress;
    }

    void printArpCache() {
        std::cout << "\n--- ARP Cache for " << name << " ---" << std::endl;
        if (arpCache.empty()) {
            std::cout << "  (empty)" << std::endl;
            return;
        }
        for (auto const& [ip, mac] : arpCache) {
            std::cout << "  IP: " << ip << " ----> MAC: " << mac << std::endl;
        }
    }
    
    void sendTraceroute(const std::string& targetIp) {
        std::cout << "\n[Traceroute from " << name << "] Tracing route to " << targetIp << "...\n";

        // If pinging itself
        if (ipAddress == targetIp) {
            std::cout << "  1. [Hop 1] " << name << " (" << ipAddress << ") - This is the local address.\n";
            return;
        }

        // Check if we are in the same subnet
        std::string nextHop = targetIp;
        bool isRemote = false;

        // Find the position of the last dot for dynamic subnet determination
        size_t localDot = ipAddress.find_last_of('.');
        size_t targetDot = targetIp.find_last_of('.');

        if (localDot != std::string::npos && targetDot != std::string::npos &&
            ipAddress.substr(0, localDot) != targetIp.substr(0, targetDot)) {

            std::cout << "  -> [Local logic] Target is in a different network. Forwarding packet to Gateway: " << gatewayIp << "\n";
            nextHop = gatewayIp;
            isRemote = true;
        }

        std::cout << "  1. [Hop 1] Exiting from PC " << name << " (" << ipAddress << ")\n";

        if (isRemote) {
            std::cout << "  2. [Hop 2] Transit through Router (Gateway: " << gatewayIp << ")\n";
            std::cout << "  3. [Hop 3] Successfully delivered to final IP: " << targetIp << " [Route complete]\n";
        }
        else {
            std::cout << "  2. [Hop 2] Direct delivery through switch to " << targetIp << " [Route complete]\n";
        }
    }
};


// Switch with simple MAC learning behaviour. Learns source MAC -> ingress port mappings and forwards or broadcasts frames accordingly.
class Switch : public BaseNode {
private:
    std::map<std::string, int> macTable;

public:
    Switch(std::string n, std::string mac) : BaseNode(n, mac) {}

    void receivePacket(Packet pkt, int ingressPort) override {
        std::cout << "[Switch " << name << "] Packet received on port " << ingressPort
            << " from " << pkt.sourceMac << " to " << pkt.destMac << std::endl;

        // Learning: remember which port the source MAC arrived on.
        macTable[pkt.sourceMac] = ingressPort;

        if (pkt.destMac == "FF:FF:FF:FF:FF:FF") {
            // Broadcast (unknown/broadcast MAC)
            broadcast(pkt, ingressPort);
        }
        else if (macTable.count(pkt.destMac)) {
            // Known destination MAC: forward out the learned port.
            int egressPort = macTable[pkt.destMac];
            if (ports.count(egressPort)) {
                Link link = ports[egressPort];
                // Forward packet to peer node and specify peer ingress port.
                link.toNode->receivePacket(pkt, link.toPort);
            }
        }
        else {
            // Unknown destination: flood out all ports except ingress.
            broadcast(pkt, ingressPort);
        }
    }


    // Print MAC table entries
    void printMacTable() {
        std::cout << "\n[Switch " << name << "] MAC Table:" << std::endl;
        if (macTable.empty()) {
            std::cout << "  (empty)" << std::endl;
            return;
        }
        for (const auto& entry : macTable) {
            std::cout << "  MAC: " << entry.first << " -> port " << entry.second << std::endl;
        }
    }
    

private:
    void broadcast(Packet pkt, int ingressPort) {
        for (auto const& [port, link] : ports) {
            if (port != ingressPort) {
                link.toNode->receivePacket(pkt, link.toPort);
            }
        }
    }
};

struct RouterInterface {
    std::string ipAddress;
    std::string macAddress;
};

// IP helper functions for routing and longest prefix matching
inline uint32_t ipToUint(const std::string& ipStr) {
    unsigned int a = 0, b = 0, c = 0, d = 0;
    if (sscanf(ipStr.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return 0;
    return (a << 24) | (b << 16) | (c << 8) | d;
}

inline std::string uintToIp(uint32_t val) {
    return std::to_string((val >> 24) & 0xFF) + "." +
           std::to_string((val >> 16) & 0xFF) + "." +
           std::to_string((val >> 8) & 0xFF) + "." +
           std::to_string(val & 0xFF);
}

inline uint32_t parseMask(const std::string& maskStr) {
    if (maskStr.empty()) return 0xFFFFFF00; // default /24
    if (maskStr[0] == '/') {
        int bits = std::stoi(maskStr.substr(1));
        if (bits <= 0) return 0;
        if (bits >= 32) return 0xFFFFFFFF;
        return (0xFFFFFFFF << (32 - bits));
    }
    if (maskStr.find('.') == std::string::npos) {
        int bits = std::stoi(maskStr);
        if (bits <= 0) return 0;
        if (bits >= 32) return 0xFFFFFFFF;
        return (0xFFFFFFFF << (32 - bits));
    }
    return ipToUint(maskStr);
}

inline int countMaskBits(uint32_t mask) {
    int cnt = 0;
    while (mask) {
        cnt += (mask & 1);
        mask >>= 1;
    }
    return cnt;
}

struct Route {
    std::string destNet;    // e.g. "192.168.2.0"
    std::string mask;       // e.g. "255.255.255.0"
    std::string nextHop;    // e.g. "10.0.0.2" or "Direct"
    int port;               // local egress interface port
    bool isStatic;          // true if static route, false if directly connected
};

// Router with static routing, multi-hop packet forwarding, DHCP, and ARP handling.
class Router : public BaseNode {
private:
    std::map<int, RouterInterface> interfaces;
    std::vector<Route> routingTable;

    // DHCP pool: port -> next available host number within that subnet
    std::map<int, int> dhcpPoolNextIp;
    // DHCP leases: client MAC -> assigned IP
    std::map<std::string, std::string> dhcpLeases;
    // Blacklist of IPs
    std::vector<std::string> blockedIps;

public:
    Router(std::string n, std::string mac) : BaseNode(n, mac) {}

    // Configure a router interface: assign an IP and MAC for a local port
    // and automatically register the directly connected network in the routing table.
    void configureInterface(int port, std::string ip, std::string mac) {
        interfaces[port] = { ip, mac };

        // Determine base subnet for /24 directly connected network
        size_t lastDot = ip.find_last_of('.');
        std::string baseNet = (lastDot != std::string::npos) ? (ip.substr(0, lastDot + 1) + "0") : ip;

        // Remove any prior connected route for this port
        for (auto it = routingTable.begin(); it != routingTable.end(); ) {
            if (!it->isStatic && it->port == port) {
                it = routingTable.erase(it);
            } else {
                ++it;
            }
        }
        // Register directly connected route
        routingTable.push_back({ baseNet, "255.255.255.0", "Direct", port, false });

        // Initialize the DHCP pool for this port (for example, with .10)
        dhcpPoolNextIp[port] = 10;
        std::cout << "[Router " << name << "] Configured interface " << port << " with IP " << ip
                  << " (Subnet: " << baseNet << "/24)" << std::endl;
    }

    bool deleteInterface(int port) {
        if (!interfaces.count(port)) return false;
        interfaces.erase(port);
        dhcpPoolNextIp.erase(port);
        for (auto it = routingTable.begin(); it != routingTable.end(); ) {
            if (!it->isStatic && it->port == port) {
                it = routingTable.erase(it);
            } else {
                ++it;
            }
        }
        std::cout << "[Router " << name << "] Removed interface on port " << port << std::endl;
        return true;
    }

    bool addStaticRoute(const std::string& destNet, const std::string& mask, const std::string& nextHop, int port = -1) {
        uint32_t maskVal = parseMask(mask);
        std::string canonicalMask = uintToIp(maskVal);

        uint32_t netVal = ipToUint(destNet) & maskVal;
        std::string canonicalNet = uintToIp(netVal);

        // If port not specified, resolve egress port by checking which interface subnet matches nextHop
        if (port < 0) {
            uint32_t nhVal = ipToUint(nextHop);
            for (const auto& [p, iface] : interfaces) {
                uint32_t ifIp = ipToUint(iface.ipAddress);
                uint32_t ifMask = 0xFFFFFF00; // default /24
                if ((nhVal & ifMask) == (ifIp & ifMask)) {
                    port = p;
                    break;
                }
            }
            if (port < 0) {
                if (!interfaces.empty()) port = interfaces.begin()->first;
                else port = 0;
            }
        }

        // Replace any existing route with the exact same destNet & mask
        for (auto it = routingTable.begin(); it != routingTable.end(); ) {
            if (it->isStatic && it->destNet == canonicalNet && it->mask == canonicalMask) {
                it = routingTable.erase(it);
            } else {
                ++it;
            }
        }

        routingTable.push_back({ canonicalNet, canonicalMask, nextHop, port, true });
        std::cout << "[Router " << name << "] Added static route: " << canonicalNet << " / " << canonicalMask
                  << " via " << nextHop << " (Port " << port << ")" << std::endl;
        return true;
    }

    bool deleteStaticRoute(const std::string& destNet) {
        bool found = false;
        for (auto it = routingTable.begin(); it != routingTable.end(); ) {
            if (it->isStatic && (it->destNet == destNet || it->destNet.find(destNet) != std::string::npos)) {
                it = routingTable.erase(it);
                found = true;
            } else {
                ++it;
            }
        }
        if (found) {
            std::cout << "[Router " << name << "] Removed static route to " << destNet << std::endl;
        }
        return found;
    }

    const Route* findRoute(const std::string& destIp) const {
        uint32_t targetVal = ipToUint(destIp);
        const Route* bestRoute = nullptr;
        int bestBits = -1;

        for (const auto& r : routingTable) {
            uint32_t maskVal = parseMask(r.mask);
            uint32_t netVal = ipToUint(r.destNet);
            if ((targetVal & maskVal) == (netVal & maskVal)) {
                int bits = countMaskBits(maskVal);
                if (bits > bestBits) {
                    bestBits = bits;
                    bestRoute = &r;
                }
            }
        }
        return bestRoute;
    }

    const std::vector<Route>& getRoutingTable() const {
        return routingTable;
    }

    const std::map<int, RouterInterface>& getInterfaces() const {
        return interfaces;
    }

    void receivePacket(Packet pkt, int ingressPort) override {
        for (const auto& blocked : blockedIps) {
            if (pkt.sourceIp == blocked) { // Check if the packet came from a blocked IP
                std::cout << "[FIREWALL BLOCK] Router " << name << " DROPPED packet from " << pkt.sourceIp << " (Address is on the blacklist!)\n";
                return; // Stop processing, packet is dropped
            }
        }
        // 1. Handle DHCP DISCOVER (Step 1): prepare candidate address and send DHCP OFFER (Step 2)
        if (pkt.type == Protocol::DHCP_DISCOVER) {
            if (!interfaces.count(ingressPort)) return;

            std::cout << "[Router " << name << "] [DHCP Step 1] Received DHCP DISCOVER on port " << ingressPort
                      << " from MAC " << pkt.sourceMac << std::endl;

            std::string fullIp = interfaces[ingressPort].ipAddress; 
            size_t lastDot = fullIp.find_last_of('.');
            std::string baseNet = fullIp.substr(0, lastDot + 1);

            std::string offeredIp;
            if (dhcpLeases.count(pkt.sourceMac)) {
                offeredIp = dhcpLeases[pkt.sourceMac];
            } else {
                offeredIp = baseNet + std::to_string(dhcpPoolNextIp[ingressPort]);
            }
            std::string gwIp = interfaces[ingressPort].ipAddress;

            std::cout << "[Router " << name << "] [DHCP Step 2] Sending DHCP OFFER for IP: " << offeredIp
                      << " to MAC " << pkt.sourceMac << " via port " << ingressPort << std::endl;

            // Offer payload: offered IP, gateway IP, client MAC, server IP
            std::string offerData = offeredIp + "," + gwIp + "," + pkt.sourceMac + "," + interfaces[ingressPort].ipAddress;

            Packet offer{ interfaces[ingressPort].ipAddress, "255.255.255.255", interfaces[ingressPort].macAddress, "FF:FF:FF:FF:FF:FF", Protocol::DHCP_OFFER, offerData };
            if (ports.count(ingressPort)) ports[ingressPort].toNode->receivePacket(offer, ports[ingressPort].toPort);
            return;
        }

        // 2. Handle DHCP REQUEST (Step 3): commit lease and send DHCP ACK (Step 4)
        if (pkt.type == Protocol::DHCP_REQUEST) {
            if (!interfaces.count(ingressPort)) return;

            // Payload: "REQUESTED_IP,GATEWAY_IP,CLIENT_MAC,SERVER_IP"
            size_t firstComma = pkt.payload.find(',');
            size_t secondComma = (firstComma != std::string::npos) ? pkt.payload.find(',', firstComma + 1) : std::string::npos;
            size_t thirdComma = (secondComma != std::string::npos) ? pkt.payload.find(',', secondComma + 1) : std::string::npos;

            std::string reqIp = (firstComma != std::string::npos) ? pkt.payload.substr(0, firstComma) : "";
            std::string gwIp = (firstComma != std::string::npos && secondComma != std::string::npos)
                ? pkt.payload.substr(firstComma + 1, secondComma - (firstComma + 1)) : "";
            std::string clientMac = (secondComma != std::string::npos)
                ? (thirdComma != std::string::npos ? pkt.payload.substr(secondComma + 1, thirdComma - (secondComma + 1)) : pkt.payload.substr(secondComma + 1))
                : pkt.sourceMac;
            std::string serverIp = (thirdComma != std::string::npos) ? pkt.payload.substr(thirdComma + 1) : "";

            std::cout << "[Router " << name << "] [DHCP Step 3] Received DHCP REQUEST for IP: " << reqIp
                      << " from MAC " << clientMac << " on port " << ingressPort << std::endl;

            // Commit lease and increment pool next IP if it was a new allocation
            if (!dhcpLeases.count(clientMac)) {
                dhcpLeases[clientMac] = reqIp;
                dhcpPoolNextIp[ingressPort]++;
            }

            std::cout << "[Router " << name << "] [DHCP Step 4] Committing lease. Sending DHCP ACK for IP: "
                      << reqIp << " to MAC " << clientMac << std::endl;

            std::string ackData = reqIp + "," + gwIp + "," + clientMac + "," + interfaces[ingressPort].ipAddress;
            Packet ack{ interfaces[ingressPort].ipAddress, "255.255.255.255", interfaces[ingressPort].macAddress, "FF:FF:FF:FF:FF:FF", Protocol::DHCP_ACK, ackData };
            if (ports.count(ingressPort)) ports[ingressPort].toNode->receivePacket(ack, ports[ingressPort].toPort);
            return;
        }

        // 3. ARP handling for router interfaces: if request targets this interface, reply
        if (pkt.type == Protocol::ARP_REQUEST) {
            if (pkt.destIp == interfaces[ingressPort].ipAddress) {
                Packet arpReply{ interfaces[ingressPort].ipAddress, pkt.sourceIp, interfaces[ingressPort].macAddress, pkt.sourceMac, Protocol::ARP_REPLY, "I am Router" };
                if (ports.count(ingressPort)) ports[ingressPort].toNode->receivePacket(arpReply, ports[ingressPort].toPort);
            }
            return;
        }

        // 4. ICMP Ping targeting any interface of this router -> send Echo Reply!
        if (pkt.type == Protocol::ICMP) {
            for (const auto& [p, iface] : interfaces) {
                if (pkt.destIp == iface.ipAddress) {
                    std::cout << "[Router " << name << "] SUCCESS! Received ICMP Ping for local interface "
                              << iface.ipAddress << ". Sending Echo Reply...\n";
                    Packet reply{ iface.ipAddress, pkt.sourceIp, iface.macAddress, pkt.sourceMac, Protocol::ICMP, "Ping Reply" };
                    if (ports.count(ingressPort)) ports[ingressPort].toNode->receivePacket(reply, ports[ingressPort].toPort);
                    return;
                }
            }
        }

        // 5. L3 routing: forward packet using Longest Prefix Match
        const Route* route = findRoute(pkt.destIp);
        if (!route) {
            std::cout << "[Router " << name << "] DROPPED: No route to destination IP " << pkt.destIp << "!\n";
            return;
        }

        int egressPort = route->port;
        if (!interfaces.count(egressPort)) {
            std::string autoMac = macAddress;
            size_t lastColon = autoMac.find_last_of(':');
            if (lastColon != std::string::npos) {
                unsigned int lastB = 0;
                sscanf(autoMac.substr(lastColon + 1).c_str(), "%x", &lastB);
                char buf[3];
                snprintf(buf, sizeof(buf), "%02X", (lastB + egressPort + 1) % 256);
                autoMac = autoMac.substr(0, lastColon + 1) + buf;
            }
            interfaces[egressPort] = { route->nextHop != "Direct" ? route->nextHop : "0.0.0.0", autoMac };
        }

        pkt.ttl--;
        if (pkt.ttl <= 0) {
            std::cout << "[Router " << name << "] TTL expired for packet to " << pkt.destIp << ". Packet dropped.\n";
            return;
        }

        if (route->isStatic) {
            std::cout << "[Router " << name << "] Route found: Forwarding packet to " << pkt.destIp
                      << " via Next-Hop " << route->nextHop << " out of port " << egressPort << " (TTL=" << pkt.ttl << ")\n";
        } else {
            std::cout << "[Router " << name << "] Route found: Directly connected delivery to " << pkt.destIp
                      << " out of port " << egressPort << " (TTL=" << pkt.ttl << ")\n";
        }

        // Rewrite L2 source MAC to the router's egress interface MAC
        pkt.sourceMac = interfaces[egressPort].macAddress;
        pkt.destMac = "FF:FF:FF:FF:FF:FF";

        if (ports.count(egressPort)) {
            ports[egressPort].toNode->receivePacket(pkt, ports[egressPort].toPort);
        } else {
            std::cout << "[Router " << name << "] Port " << egressPort << " has no cable connected!\n";
        }
    }

    // Print router interfaces and routing table information
    void printRoutingTable() const {
        std::cout << "\n===============================================================================\n";
        std::cout << "                   ROUTING TABLE FOR " << name << "\n";
        std::cout << "===============================================================================\n";
        std::cout << " Destination Network   Netmask           Gateway (Next Hop)  Port  Type\n";
        std::cout << " -------------------   ---------------   ------------------  ----  ---------\n";
        if (routingTable.empty()) {
            std::cout << "  (No routes configured)\n";
        } else {
            for (const auto& r : routingTable) {
                char buf[128];
                snprintf(buf, sizeof(buf), " %-21s %-17s %-19s %-5d %s\n",
                         r.destNet.c_str(), r.mask.c_str(), r.nextHop.c_str(),
                         r.port, (r.isStatic ? "STATIC" : "CONNECTED"));
                std::cout << buf;
            }
        }
        std::cout << "===============================================================================\n";
    }

    std::string getRoutesJson() const {
        std::stringstream ss;
        ss << "[";
        for (size_t i = 0; i < routingTable.size(); ++i) {
            const auto& r = routingTable[i];
            ss << "{\"dest\":\"" << r.destNet << "\",\"mask\":\"" << r.mask
               << "\",\"nextHop\":\"" << r.nextHop << "\",\"port\":" << r.port
               << ",\"isStatic\":" << (r.isStatic ? "true" : "false") << "}";
            if (i + 1 < routingTable.size()) ss << ",";
        }
        ss << "]";
        return ss.str();
    }

    void printInterfaces() const {
        std::cout << "\n--------------------------------------------------" << std::endl;
        std::cout << "  ROUTER INTERFACES AND ROUTING: " << getName() << std::endl;
        std::cout << "--------------------------------------------------" << std::endl;

        if (interfaces.empty()) {
            std::cout << "  (No ports have been configured yet. Use set_router_ip)" << std::endl;
        }
        else {
            // We go through all configured router interfaces
            for (const auto& pair : interfaces) {
                int portNum = pair.first;
                auto interfaceInfo = pair.second; // Assume that .ipAddress and .macAddress are stored here

                std::cout << "  [ Port " << portNum << " ]" << std::endl;
                std::cout << "    * Subnet IP address: " << interfaceInfo.ipAddress << std::endl;
                std::cout << "    * Port MAC Addresses:   " << interfaceInfo.macAddress << std::endl;
                std::cout << "--------------------------------------------------" << std::endl;
            }
        }
    }

    void blockIp(const std::string& ip) {
        blockedIps.push_back(ip);
        std::cout << "[Firewall " << name << "] IP address " << ip << " has been successfully BLOCKED for inter-network transit.\n";
    }

    void unblockIp(const std::string& ip) {
        for (auto it = blockedIps.begin(); it != blockedIps.end(); ++it) {
            if (*it == ip) {
                blockedIps.erase(it);
                std::cout << "[Firewall " << name << "] IP address " << ip << " has been unblocked.\n";
                return;
            }
        }
    }

private:
    void sendOut(int localPort, Packet pkt) {
        if (ports.count(localPort)) {
            Link link = ports[localPort];
            link.toNode->receivePacket(pkt, link.toPort);
        }
    }
};

// Basic server that can act as a DNS resolver and respond to simple pings.
class Server : public BaseNode {
private:
    std::string ipAddress;
    // DNS database: domain -> IP
    std::map<std::string, std::string> dnsDatabase;

public:
    Server(std::string n, std::string mac, std::string ip)
        : BaseNode(n, mac), ipAddress(ip) {
    }

    void registerDomain(std::string domain, std::string ip) {
        dnsDatabase[domain] = ip;
    }

    void setIpAddress(std::string ip) {
        ipAddress = ip;
    }

    std::string getIpAddress() const override {
        return ipAddress;
    }

    std::map<std::string, std::string> getDnsDatabase() const {
        return dnsDatabase;
    }

    void receivePacket(Packet pkt, int ingressPort) override {
        // Only respond if the packet targets this server IP or is broadcasted on L2
        if (pkt.destIp != ipAddress && pkt.destMac != "FF:FF:FF:FF:FF:FF") return;

        if (pkt.type == Protocol::DNS_REQUEST) {
            std::cout << "[" << name << " (DNS Server)] Received DNS request for: " << pkt.payload << std::endl;
            std::string resolvedIp = "0.0.0.0";
            if (dnsDatabase.count(pkt.payload)) {
                resolvedIp = dnsDatabase[pkt.payload];
            }

            Packet reply{ ipAddress, pkt.sourceIp, macAddress, pkt.sourceMac, Protocol::DNS_REPLY, resolvedIp };
            if (ports.count(0)) ports[0].toNode->receivePacket(reply, ports[0].toPort);
        }
        else if (pkt.type == Protocol::ICMP) {
            // Received a ping - application-level echo behaviour could be added here
            std::cout << "[" << name << " Server] SUCCESS! Received Ping. Sending echo reply..." << std::endl;
        }
    }
};


