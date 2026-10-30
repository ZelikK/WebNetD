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

    void executeActualPing(std::string targetIp) {
        // Actual ICMP send helper (keeps call site separation for DNS flow)
        sendPing(targetIp);
    }

public:
    Host(std::string n, std::string mac, std::string dnsServer)
        : BaseNode(n, mac), dnsServerIp(dnsServer) {
    }

    // Initiate DHCP discovery on local port 0.
    void requestIP() {
        std::cout << "\n[" << name << "] Booting up. Sending DHCP DISCOVER..." << std::endl;
        Packet dhcpDiscover{ "0.0.0.0", "255.255.255.255", macAddress, "FF:FF:FF:FF:FF:FF", Protocol::DHCP_DISCOVER, "" };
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
        if (targetIp.substr(0, 9) != ipAddress.substr(0, 9)) {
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
        if (pkt.type == Protocol::DHCP_OFFER) {
            // Expect payload in format: "IP,GATEWAY,TARGET_MAC"
            size_t firstComma = pkt.payload.find(',');
            size_t secondComma = pkt.payload.find(',', firstComma + 1);

            std::string assignedIp = pkt.payload.substr(0, firstComma);
            std::string gwIp = pkt.payload.substr(firstComma + 1, secondComma - (firstComma + 1));
            std::string targetMac = pkt.payload.substr(secondComma + 1);

            // Critical check: ignore offers not addressed to this host's MAC.
            if (targetMac != macAddress) {
                return;
            }

            ipAddress = assignedIp;
            gatewayIp = gwIp;
            std::cout << "[" << name << "] DHCP SUCCESS! Assigned IP: " << ipAddress << ", Gateway: " << gatewayIp << std::endl;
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
            std::cout << "[" << name << "] SUCCESS! Received ICMP Response!" << std::endl;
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

// Router with simple routing behaviour. Supports basic DHCP, ARP handling
// for its configured interfaces and forwards packets based on a routing table.
class Router : public BaseNode {
private:
    std::map<int, RouterInterface> interfaces;
    std::map<std::string, int> routingTable;

    // DHCP pool: port -> next available host number within that subnet
    std::map<int, int> dhcpPoolNextIp;
	// Blacklist of IPs
    std::vector<std::string> blockedIps;

public:
    Router(std::string n, std::string mac) : BaseNode(n, mac) {}

    // Configure a router interface: assign an IP and MAC for a local port
    // and register the network in the routing table.
    void configureInterface(int port, std::string ip, std::string mac) {
        interfaces[port] = { ip, mac };
        std::string network = ip.substr(0, 10);
        routingTable[network] = port;

        // Initialize the DHCP pool for this port (for example, with .10)
        dhcpPoolNextIp[port] = 10;
        std::cout << "[Router " << name << "] Configured interface " << port << " with IP " << ip << std::endl;
    }

    void receivePacket(Packet pkt, int ingressPort) override {
        
        for (const auto& blocked : blockedIps) {
            if (pkt.sourceIp == blocked) { // Check if the packet came from a blocked IP
                std::cout << "[FIREWALL BLOCK] Router " << name << " DROPPED packet from " << pkt.sourceIp << " (Address is on the blacklist!)\n";
                return; // Stop processing, packet is dropped
            }
        }
        // 1. Handle DHCP DISCOVER: allocate an address and send DHCP OFFER
        if (pkt.type == Protocol::DHCP_DISCOVER) {
            std::cout << "[Router " << name << "] Received DHCP DISCOVER on port " << ingressPort << std::endl;

            // Generate a new IP based on the interface's base network

            std::string fullIp = interfaces[ingressPort].ipAddress; 
            size_t lastDot = fullIp.find_last_of('.');
            std::string baseNet = fullIp.substr(0, lastDot + 1);
            std::string assignedIp = baseNet + std::to_string(dhcpPoolNextIp[ingressPort]++);
            std::string gwIp = interfaces[ingressPort].ipAddress;

            //std::string baseNet = interfaces[ingressPort].ipAddress.substr(0, 10);
            //std::string assignedIp = baseNet + std::to_string(dhcpPoolNextIp[ingressPort]++);
            //std::string gwIp = interfaces[ingressPort].ipAddress;

            std::cout << "[Router " << name << "] Offering IP: " << assignedIp << " to MAC " << pkt.sourceMac << " via DHCP" << std::endl;

            // Offer payload contains: assigned IP, gateway IP and client MAC
            std::string offerData = assignedIp + "," + gwIp + "," + pkt.sourceMac;

            Packet offer{ interfaces[ingressPort].ipAddress, "255.255.255.255", interfaces[ingressPort].macAddress, "FF:FF:FF:FF:FF:FF", Protocol::DHCP_OFFER, offerData };
            if (ports.count(ingressPort)) ports[ingressPort].toNode->receivePacket(offer, ports[ingressPort].toPort);
            return;
        }

        // 2. ARP handling for router interfaces: if request targets this interface, reply
        if (pkt.type == Protocol::ARP_REQUEST) {
            if (pkt.destIp == interfaces[ingressPort].ipAddress) {
                Packet arpReply{ interfaces[ingressPort].ipAddress, pkt.sourceIp, interfaces[ingressPort].macAddress, pkt.sourceMac, Protocol::ARP_REPLY, "I am Router" };
                if (ports.count(ingressPort)) ports[ingressPort].toNode->receivePacket(arpReply, ports[ingressPort].toPort);
            }
            return;
        }

        // 3. Basic L3 routing: forward if a route to destination network is known
        std::string destNetwork = pkt.destIp.substr(0, 10);
        if (routingTable.count(destNetwork)) {
            int egressPort = routingTable[destNetwork];
            std::cout << "[Router] Route found! Forwarding packet out of port " << egressPort << std::endl;

            pkt.ttl--;
            if (pkt.ttl <= 0) {
                std::cout << "[Router] TTL expired. Packet dropped." << std::endl;
                return;
            }

            // Rewrite L2 source MAC to the router's egress interface MAC
            pkt.sourceMac = interfaces[egressPort].macAddress;

            // Simplification: set destination MAC to broadcast so the downstream
            // switch will deliver the frame and the host with matching IP will
            // process it (avoids implementing a full router ARP cache here).
            pkt.destMac = "FF:FF:FF:FF:FF:FF";

            if (ports.count(egressPort)) {
                ports[egressPort].toNode->receivePacket(pkt, ports[egressPort].toPort);
            }
        }
    }

    // Print router interfaces and routing information
    void printRoutingTable() {
        std::cout << "\n--- Routing Table / Interfaces for " << name << " ---" << std::endl;
        for (auto const& [port, inter] : interfaces) {
            std::cout << "  Port " << port << ": IP " << inter.ipAddress
                << " [MAC: " << inter.macAddress << "]" << std::endl;
        }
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


