#include <iostream>
#include <memory>
#include <string>
#include <vector>
#include <sstream>
#include <clocale>
#include <fstream>
#include <chrono>
#include <ctime>
#include <emscripten/bind.h>

#include "BaseNode.h"
#include "packet.h"

using namespace emscripten;

#ifndef _WIN32
#define SetConsoleOutputCP(x)
#define SetConsoleCP(x)
#define CP_UTF8 0
#endif

struct CableConnection {
    std::string node1;
    int port1;
    std::string node2;
    int port2;
};

std::vector<std::shared_ptr<Host>>   userHosts;
std::vector<std::shared_ptr<Switch>> userSwitches;
std::vector<std::shared_ptr<Router>> userRouters;
std::vector<std::shared_ptr<Server>> userServers;
std::vector<CableConnection>         networkCables;

std::string defaultDnsIp = "10.0.0.5";

std::string getCurrentTimeStr() {
    auto now = std::chrono::system_clock::now();
    std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::string t = std::ctime(&time);
    if (!t.empty() && t.back() == '\n') t.pop_back();
    return t;
}

void logAction(const std::string& msg) {
    std::ofstream f("actions.log", std::ios::app);
    f << "[" << getCurrentTimeStr() << "] " << msg << "\n";
}

void logNetwork(const std::string& msg) {
    std::ofstream f("network.log", std::ios::app);
    f << "[" << getCurrentTimeStr() << "] " << msg << "\n";
}

std::string jsReadLog(std::string type) {
    std::ifstream f(type + ".log");
    if (!f.is_open()) return "";
    std::stringstream buffer;
    buffer << f.rdbuf();
    return buffer.str();
}

std::string jsClearLog(std::string type) {
    std::ofstream f(type + ".log", std::ios::trunc);
    return "Log cleared.";
}

// ============================================================
// Helpers
// ============================================================
std::shared_ptr<BaseNode> findAnyNode(const std::string& name) {
    for (auto& h  : userHosts)    if (h->getName()  == name) return h;
    for (auto& s  : userSwitches) if (s->getName()  == name) return s;
    for (auto& r  : userRouters)  if (r->getName()  == name) return r;
    for (auto& sv : userServers)  if (sv->getName() == name) return sv;
    return nullptr;
}

// Capture std::cout into a string during f()
#define WITH_LOG(varName, body) \
    std::string varName; \
    { \
        std::streambuf* _old = std::cout.rdbuf(); \
        std::stringstream _ss; \
        std::cout.rdbuf(_ss.rdbuf()); \
        body \
        std::cout.rdbuf(_old); \
        varName = _ss.str(); \
        if (!varName.empty()) logNetwork(varName); \
    }

// Build a response that embeds the raw simulation log for JS animation
// plus the formatted user-facing text.
std::string makeResponse(const std::string& simLog, const std::string& userText) {
    return "__SIMLOG__\n" + simLog + "__ENDLOG__\n" + userText;
}

// ============================================================
// Device creation
// ============================================================
bool jsCreatePc(std::string name, std::string mac, std::string /*staticIp*/) {
    if (findAnyNode(name)) return false;
    auto pc = std::make_shared<Host>(name, mac, defaultDnsIp);
    userHosts.push_back(pc);
    logAction("Created PC: " + name + " (MAC: " + mac + ")");
    return true;
}

bool jsCreateSwitch(std::string name, std::string mac) {
    if (findAnyNode(name)) return false;
    userSwitches.push_back(std::make_shared<Switch>(name, mac));
    logAction("Created Switch: " + name + " (MAC: " + mac + ")");
    return true;
}

bool jsCreateRouter(std::string name, std::string mac) {
    if (findAnyNode(name)) return false;
    userRouters.push_back(std::make_shared<Router>(name, mac));
    logAction("Created Router: " + name + " (MAC: " + mac + ")");
    return true;
}

bool jsCreateServer(std::string name, std::string mac, std::string ip, std::string domain) {
    if (findAnyNode(name)) return false;
    defaultDnsIp = ip;
    auto srv = std::make_shared<Server>(name, mac, ip);
    srv->registerDomain(domain, ip);
    userServers.push_back(srv);
    logAction("Created Server: " + name + " (MAC: " + mac + ", IP: " + ip + ", Domain: " + domain + ")");
    return true;
}

bool jsUpdateServer(std::string name, std::string ip, std::string domain) {
    for (auto& s : userServers) {
        if (s->getName() == name) {
            s->setIpAddress(ip);
            s->registerDomain(domain, ip);
            defaultDnsIp = ip;
            logAction("Updated Server: " + name + " (IP: " + ip + ", Domain: " + domain + ")");
            return true;
        }
    }
    return false;
}

// ============================================================
// Network management
// ============================================================
bool jsSetRouterIp(std::string routerName, int portNum, std::string ip, std::string ifMac) {
    for (auto& r : userRouters) {
        if (r->getName() == routerName) {
            WITH_LOG(_, r->configureInterface(portNum, ip, ifMac);)
            return true;
        }
    }
    return false;
}

bool jsConnectDevices(std::string n1, int p1, std::string n2, int p2) {
    auto d1 = findAnyNode(n1), d2 = findAnyNode(n2);
    if (!d1 || !d2) return false;
    WITH_LOG(_, BaseNode::connect(d1, p1, d2, p2);)
    networkCables.push_back({n1, p1, n2, p2});
    logAction("Connected " + n1 + " (Port " + std::to_string(p1) + ") to " + n2 + " (Port " + std::to_string(p2) + ")");
    return true;
}

bool jsDisconnectCables(std::string n1, std::string n2) {
    for (auto it = networkCables.begin(); it != networkCables.end(); ++it) {
        if ((it->node1==n1 && it->node2==n2)||(it->node1==n2 && it->node2==n1)) {
            networkCables.erase(it);
            logAction("Disconnected cable between " + n1 + " and " + n2);
            return true;
        }
    }
    return false;
}

bool jsDeleteDevice(std::string name) {
    bool del = false;
    auto tryErase = [&](auto& vec) {
        for (auto it=vec.begin();it!=vec.end();++it)
            if ((*it)->getName()==name) { vec.erase(it); del=true; return; }
    };
    tryErase(userHosts); tryErase(userSwitches);
    tryErase(userRouters); tryErase(userServers);
    if (del) {
        networkCables.erase(std::remove_if(networkCables.begin(), networkCables.end(),
            [&](const CableConnection& c){ return c.node1==name||c.node2==name; }),
            networkCables.end());
        logAction("Deleted device: " + name);
    }
    return del;
}

void jsClearNetwork() {
    userHosts.clear(); userSwitches.clear();
    userRouters.clear(); userServers.clear();
    networkCables.clear();
    logAction("Cleared entire network topology.");
}

// ============================================================
// PING — Windows cmd style output + __SIMLOG__ for animation
// ============================================================
std::string jsSendPing(std::string hostName, std::string targetIp) {
    for (auto& pc : userHosts) {
        if (pc->getName() != hostName) continue;

        std::streambuf* old = std::cout.rdbuf();
        std::stringstream log;
        std::cout.rdbuf(log.rdbuf());

        // First call: ARP resolution (no ICMP if cache was empty)
        pc->sendPing(targetIp);
        // Second call: ICMP using ARP cache → generates "SUCCESS" if reachable
        pc->sendPing(targetIp);

        std::cout.rdbuf(old);
        std::string simLog = log.str();
        if (!simLog.empty()) logNetwork(simLog);

        bool success    = simLog.find("SUCCESS")  != std::string::npos;
        bool firewalled = simLog.find("FIREWALL") != std::string::npos ||
                          simLog.find("BLOCK")    != std::string::npos;

        std::stringstream user;
        user << "\nPinging " << targetIp << " with 32 bytes of data:\n";
        if (success) {
            for (int i=0;i<4;i++)
                user << "Reply from " << targetIp << ": bytes=32 time<1ms TTL=64\n";
            user << "\nPing statistics for " << targetIp << ":\n";
            user << "    Packets: Sent = 4, Received = 4, Lost = 0 (0% loss),\n";
            user << "Approximate round trip times in milli-seconds:\n";
            user << "    Minimum = 0ms, Maximum = 0ms, Average = 0ms\n";
        } else if (firewalled) {
            for (int i=0;i<4;i++) user << "Request timed out.\n";
            user << "\nPing statistics for " << targetIp << ":\n";
            user << "    Packets: Sent = 4, Received = 0, Lost = 4 (100% loss),\n";
        } else {
            user << "Destination host unreachable.\n\n";
            user << "Ping statistics for " << targetIp << ":\n";
            user << "    Packets: Sent = 4, Received = 0, Lost = 4 (100% loss),\n";
        }
        return makeResponse(simLog, user.str());
    }
    return "[Error] Host '" + hostName + "' not found.";
}

// ============================================================
// TRACEROUTE — Dynamic multi-hop route traversal + __SIMLOG__
// ============================================================
std::string jsSendTraceroute(std::string hostName, std::string targetIp) {
    for (auto& pc : userHosts) {
        if (pc->getName() != hostName) continue;

        std::stringstream simLog;
        std::stringstream user;

        simLog << "[Traceroute from " << hostName << "] Tracing route to " << targetIp << "...\n";
        user << "\nTracing route to " << targetIp << " over a maximum of 30 hops:\n\n";

        std::string srcIp = pc->getIpAddress();
        simLog << "[" << hostName << "] Hop 1: " << srcIp << "\n";

        if (srcIp == targetIp) {
            user << "  1    <1 ms    <1 ms    <1 ms  " << targetIp << "\n\nTrace complete.\n";
            return makeResponse(simLog.str(), user.str());
        }

        auto sameSubnet = [](const std::string& a, const std::string& b) {
            size_t d1 = a.find_last_of('.');
            size_t d2 = b.find_last_of('.');
            if (d1 == std::string::npos || d2 == std::string::npos) return false;
            return a.substr(0, d1) == b.substr(0, d2);
        };

        auto findSwitchBetween = [](const std::string& n1, const std::string& n2) -> std::string {
            for (auto& sw : userSwitches) {
                bool has1 = false, has2 = false;
                for (auto& c : networkCables) {
                    if ((c.node1 == sw->getName() && c.node2 == n1) || (c.node2 == sw->getName() && c.node1 == n1)) has1 = true;
                    if ((c.node1 == sw->getName() && c.node2 == n2) || (c.node2 == sw->getName() && c.node1 == n2)) has2 = true;
                }
                if (has1 && has2) return sw->getName();
            }
            return "";
        };

        // Determine destination node name if it's a known host or server
        std::string targetNode = targetIp;
        for (auto& h : userHosts) { if (h->getIpAddress() == targetIp) { targetNode = h->getName(); break; } }
        for (auto& s : userServers) { if (s->getIpAddress() == targetIp) { targetNode = s->getName(); break; } }

        if (sameSubnet(srcIp, targetIp)) {
            std::string swName = findSwitchBetween(hostName, targetNode);
            if (!swName.empty()) simLog << "[Switch " << swName << "] In transit\n";
            simLog << "[" << targetNode << "] Direct local delivery\n";
            user << "  1    <1 ms    <1 ms    <1 ms  " << targetIp << " [" << targetNode << "]\n";
        } else {
            std::string gwIp = pc->getGatewayIp();

            // Find router with gateway IP or connected to this host
            std::shared_ptr<Router> curRouter = nullptr;
            if (!gwIp.empty() && gwIp != "0.0.0.0") {
                for (auto& r : userRouters) {
                    for (const auto& [port, iface] : r->getInterfaces()) {
                        if (iface.ipAddress == gwIp) {
                            curRouter = r;
                            break;
                        }
                    }
                    if (curRouter) break;
                }
            }

            // Fallback: search for directly connected router or router reachable via switch
            if (!curRouter) {
                for (auto& c : networkCables) {
                    std::string peer = "";
                    if (c.node1 == hostName) peer = c.node2;
                    else if (c.node2 == hostName) peer = c.node1;
                    if (peer.empty()) continue;

                    for (auto& r : userRouters) {
                        if (r->getName() == peer) { curRouter = r; break; }
                    }
                    if (curRouter) break;

                    for (auto& sw : userSwitches) {
                        if (sw->getName() == peer) {
                            for (auto& c2 : networkCables) {
                                std::string p2 = (c2.node1 == peer) ? c2.node2 : ((c2.node2 == peer) ? c2.node1 : "");
                                for (auto& r2 : userRouters) {
                                    if (r2->getName() == p2) { curRouter = r2; break; }
                                }
                                if (curRouter) break;
                            }
                        }
                        if (curRouter) break;
                    }
                    if (curRouter) break;
                }

                if (curRouter) {
                    const auto& ifaces = curRouter->getInterfaces();
                    for (const auto& [p, iface] : ifaces) {
                        if (sameSubnet(iface.ipAddress, srcIp)) {
                            gwIp = iface.ipAddress;
                            break;
                        }
                    }
                    if (gwIp.empty() && !ifaces.empty()) gwIp = ifaces.begin()->second.ipAddress;
                }
            }

            if (!curRouter) {
                user << "  1  Destination host unreachable (No default gateway or router found).\n";
                simLog << "[" << hostName << "] Error: Default gateway not set.\n";
                return makeResponse(simLog.str(), user.str());
            }

            // Switch between host and first router
            std::string firstSw = findSwitchBetween(hostName, curRouter->getName());
            if (!firstSw.empty()) simLog << "[Switch " << firstSw << "] In transit to " << curRouter->getName() << "\n";

            int displayHop = 1;
            std::set<std::string> visitedRouters;
            std::string curIp = gwIp.empty() ? "Gateway" : gwIp;

            while (curRouter && displayHop <= 30) {
                std::string rName = curRouter->getName();
                simLog << "[Router " << rName << "] Hop " << displayHop << ": " << curIp << "\n";
                user << "  " << displayHop << "    <1 ms    <1 ms    <1 ms  " << curIp
                     << " [" << rName << "]\n";
                displayHop++;
                visitedRouters.insert(rName);

                // Check if packet destination is one of this router's own interfaces
                bool isRouterIf = false;
                for (const auto& [p, iface] : curRouter->getInterfaces()) {
                    if (iface.ipAddress == targetIp) {
                        isRouterIf = true;
                        break;
                    }
                }
                if (isRouterIf) break;

                const Route* route = curRouter->findRoute(targetIp);
                if (!route) {
                    user << "  " << displayHop << "    *        *        *     Destination network unreachable.\n";
                    simLog << "[Router " << rName << "] Destination network unreachable.\n";
                    break;
                }

                if (!route->isStatic) {
                    // Directly connected destination
                    std::string endSw = findSwitchBetween(rName, targetNode);
                    if (!endSw.empty()) simLog << "[Switch " << endSw << "] Delivery to " << targetNode << "\n";

                    simLog << "[" << targetNode << "] Hop " << displayHop << ": " << targetIp << "\n";
                    user << "  " << displayHop << "    <1 ms    <1 ms    <1 ms  " << targetIp
                         << " [" << targetNode << "]\n";
                    break;
                }

                // Static route: transit to next hop
                std::string nextHop = route->nextHop;
                std::shared_ptr<Router> nextRouter = nullptr;
                std::string hopEgressIp = nextHop;

                // 1) Match by configured interface IP
                for (auto& r : userRouters) {
                    if (visitedRouters.count(r->getName())) continue;
                    for (const auto& [p, iface] : r->getInterfaces()) {
                        if (iface.ipAddress == nextHop) {
                            nextRouter = r;
                            hopEgressIp = iface.ipAddress;
                            break;
                        }
                    }
                    if (nextRouter) break;
                }

                // 2) Match by subnet
                if (!nextRouter) {
                    for (auto& r : userRouters) {
                        if (visitedRouters.count(r->getName())) continue;
                        for (const auto& [p, iface] : r->getInterfaces()) {
                            if (sameSubnet(iface.ipAddress, nextHop)) {
                                nextRouter = r;
                                hopEgressIp = iface.ipAddress;
                                break;
                            }
                        }
                        if (nextRouter) break;
                    }
                }

                // 3) Match by physical cable on egress port or connected directly/via switch
                if (!nextRouter) {
                    int egressPort = route->port;
                    for (auto& c : networkCables) {
                        std::string peer = "";
                        int peerPort = -1;
                        if (c.node1 == rName && (egressPort < 0 || c.port1 == egressPort)) {
                            peer = c.node2; peerPort = c.port2;
                        } else if (c.node2 == rName && (egressPort < 0 || c.port2 == egressPort)) {
                            peer = c.node1; peerPort = c.port1;
                        }
                        if (peer.empty()) continue;

                        for (auto& r : userRouters) {
                            if (r->getName() == peer && !visitedRouters.count(r->getName())) {
                                nextRouter = r;
                                const auto& ifaces = nextRouter->getInterfaces();
                                if (ifaces.count(peerPort)) hopEgressIp = ifaces.at(peerPort).ipAddress;
                                break;
                            }
                        }
                        if (nextRouter) break;

                        for (auto& sw : userSwitches) {
                            if (sw->getName() == peer) {
                                for (auto& c2 : networkCables) {
                                    std::string p2 = (c2.node1 == peer && c2.node2 != rName) ? c2.node2 : ((c2.node2 == peer && c2.node1 != rName) ? c2.node1 : "");
                                    int p2Port = (c2.node1 == peer) ? c2.port2 : c2.port1;
                                    for (auto& r2 : userRouters) {
                                        if (r2->getName() == p2 && !visitedRouters.count(r2->getName())) {
                                            nextRouter = r2;
                                            const auto& ifaces = nextRouter->getInterfaces();
                                            if (ifaces.count(p2Port)) hopEgressIp = ifaces.at(p2Port).ipAddress;
                                            break;
                                        }
                                    }
                                    if (nextRouter) break;
                                }
                            }
                            if (nextRouter) break;
                        }
                        if (nextRouter) break;
                    }
                }

                // 4) Fallback: any other router that can route to targetIp
                if (!nextRouter) {
                    for (auto& r : userRouters) {
                        if (!visitedRouters.count(r->getName()) && r->findRoute(targetIp)) {
                            nextRouter = r;
                            const auto& ifaces = nextRouter->getInterfaces();
                            if (!ifaces.empty()) hopEgressIp = ifaces.begin()->second.ipAddress;
                            break;
                        }
                    }
                }

                if (!nextRouter || visitedRouters.count(nextRouter->getName())) {
                    user << "  " << displayHop << "    *        *        *     " << nextHop << " [Next-hop unreachable]\n";
                    simLog << "[Router " << rName << "] Next-hop " << nextHop << " unreachable or loop detected.\n";
                    break;
                }

                // Log switch between curRouter and nextRouter if any
                std::string midSw = findSwitchBetween(rName, nextRouter->getName());
                if (!midSw.empty()) simLog << "[Switch " << midSw << "] In transit to " << nextRouter->getName() << "\n";

                curRouter = nextRouter;
                curIp = hopEgressIp;
            }
        }

        user << "\nTrace complete.\n";
        std::string sLog = simLog.str();
        logNetwork(sLog);
        return makeResponse(sLog, user.str());
    }
    return "[Error] Host '" + hostName + "' not found.";
}

// ============================================================
// DNS + Ping
// ============================================================
std::string jsHostDns(std::string hostName, std::string domain) {
    for (auto& pc : userHosts) {
        if (pc->getName() != hostName) continue;
        std::streambuf* old = std::cout.rdbuf();
        std::stringstream log;
        std::cout.rdbuf(log.rdbuf());
        pc->sendPingByDomain(domain);
        std::cout.rdbuf(old);
        std::string simLog = log.str();
        if (!simLog.empty()) logNetwork(simLog);
        return makeResponse(simLog, simLog);
    }
    return "[Error] Host '" + hostName + "' not found.";
}

// ============================================================
// DHCP (4-Step DORA Process)
// ============================================================
std::string jsStartDhcp() {
    std::streambuf* old = std::cout.rdbuf();
    std::stringstream log;
    std::cout.rdbuf(log.rdbuf());
    if (userHosts.empty()) {
        std::cout << "No connected PCs for configuration.\n";
    } else {
        std::cout << "--- Starting 4-Step DHCP (DORA: Discover, Offer, Request, ACK) Allocation ---\n";
        for (auto& pc : userHosts) pc->requestIP();
    }
    std::cout.rdbuf(old);
    std::string simLog = log.str();
    if (!simLog.empty()) logNetwork(simLog);
    return makeResponse(simLog, simLog);
}

// ============================================================
// Inspection / info
// ============================================================
std::string jsShowLinks() {
    std::stringstream ss;
    ss << "\n=================================================================================\n";
    ss << "               NETWORK CONNECTION MAP (TOPOLOGY AND ADDRESSES)\n";
    ss << "=================================================================================\n";
    if (networkCables.empty()) {
        ss << "  (No cables connected)\n";
    } else {
        int i = 1;
        for (auto& c : networkCables) {
            auto d1 = findAnyNode(c.node1), d2 = findAnyNode(c.node2);
            std::string ip1 = d1 ? d1->getIpAddress() : "0.0.0.0";
            std::string ip2 = d2 ? d2->getIpAddress() : "0.0.0.0";
            std::string dn1 = c.node1 + (ip1!="N/A"&&ip1!="0.0.0.0"?" ("+ip1+")":"");
            std::string dn2 = c.node2 + (ip2!="N/A"&&ip2!="0.0.0.0"?" ("+ip2+")":"");
            ss<<" "<<i++<<") ["<<dn1<<" : Port "<<c.port1<<"] <=========> ["<<dn2<<" : Port "<<c.port2<<"]\n";
        }
    }
    ss << "=================================================================================\n";
    return ss.str();
}

std::string jsShowServer() {
    std::stringstream ss;
    ss << "\n==================================================\n";
    ss << "             LIST OF ACTIVE SERVERS\n";
    ss << "==================================================\n";
    if (userServers.empty()) {
        ss << "  (No servers registered)\n";
    } else {
        for (auto& s : userServers)
            ss << " * " << s->getName() << " — IP: " << defaultDnsIp << " [DNS]\n";
    }
    return ss.str();
}

std::string jsHostShowIp(std::string name) {
    for (auto& pc : userHosts) if (pc->getName()==name) return pc->getIpAddress();
    return "N/A";
}

std::string jsHostShowArp(std::string name) {
    for (auto& pc : userHosts) {
        if (pc->getName()==name) { WITH_LOG(r, pc->printArpCache();) return r; }
    }
    return "[Error] Host not found.";
}

std::string jsSwitchShowMac(std::string name) {
    for (auto& sw : userSwitches) {
        if (sw->getName()==name) { WITH_LOG(r, sw->printMacTable();) return r; }
    }
    return "[Error] Switch not found.";
}

std::string jsRouterShowRouter(std::string name) {
    for (auto& r : userRouters) {
        if (r->getName()==name) { WITH_LOG(res, r->printInterfaces();) return res; }
    }
    return "[Error] Router not found.";
}

std::string jsRouterBlockIp(std::string rName, std::string ip) {
    for (auto& r : userRouters) {
        if (r->getName()==rName) { WITH_LOG(res, r->blockIp(ip);) return res; }
    }
    return "[Error] Router not found.";
}

std::string jsRouterUnblockIp(std::string rName, std::string ip) {
    for (auto& r : userRouters) {
        if (r->getName()==rName) { WITH_LOG(res, r->unblockIp(ip);) return res; }
    }
    return "[Error] Router not found.";
}

std::string jsRouterAddRoute(std::string rName, std::string destNet, std::string mask, std::string nextHop, int port) {
    for (auto& r : userRouters) {
        if (r->getName() == rName) {
            WITH_LOG(res, r->addStaticRoute(destNet, mask, nextHop, port);)
            return res;
        }
    }
    return "[Error] Router '" + rName + "' not found.";
}

std::string jsRouterDeleteRoute(std::string rName, std::string destNet) {
    for (auto& r : userRouters) {
        if (r->getName() == rName) {
            WITH_LOG(res, bool ok = r->deleteStaticRoute(destNet);
                     if (!ok) std::cout << "[Error] Route to " << destNet << " not found on " << rName << ".\n";)
            return res;
        }
    }
    return "[Error] Router '" + rName + "' not found.";
}

std::string jsRouterShowRoutes(std::string rName) {
    for (auto& r : userRouters) {
        if (r->getName() == rName) {
            WITH_LOG(res, r->printRoutingTable();)
            return res;
        }
    }
    return "[Error] Router '" + rName + "' not found.";
}

std::string jsRouterGetRoutesJson(std::string rName) {
    for (auto& r : userRouters) {
        if (r->getName() == rName) {
            return r->getRoutesJson();
        }
    }
    return "[]";
}

std::string jsRouterDeleteInterface(std::string rName, int port) {
    for (auto& r : userRouters) {
        if (r->getName() == rName) {
            WITH_LOG(res, bool ok = r->deleteInterface(port);
                     if (!ok) std::cout << "[Error] Interface on port " << port << " not found on " << rName << ".\n";)
            return res;
        }
    }
    return "[Error] Router '" + rName + "' not found.";
}

// ============================================================
// JSON helpers for canvas sync
// ============================================================
std::string jsGetTopologyJson() {
    std::stringstream ss;
    ss << "[";
    for (size_t i=0; i<networkCables.size(); ++i) {
        auto& c = networkCables[i];
        auto d1=findAnyNode(c.node1), d2=findAnyNode(c.node2);
        std::string ip1=d1?d1->getIpAddress():"0.0.0.0";
        std::string ip2=d2?d2->getIpAddress():"0.0.0.0";
        ss<<"{\"from\":\""<<c.node1<<"\",\"port1\":"<<c.port1
          <<",\"to\":\""<<c.node2<<"\",\"port2\":"<<c.port2
          <<",\"ip1\":\""<<ip1<<"\",\"ip2\":\""<<ip2<<"\"}";
        if (i<networkCables.size()-1) ss<<",";
    }
    ss << "]";
    return ss.str();
}

std::string jsGetDevicesJson() {
    std::stringstream ss;
    ss << "[";
    bool first = true;
    auto add = [&](const std::string& name, const std::string& type,
                   const std::string& mac,  const std::string& ip) {
        if (!first) ss<<",";
        ss<<"{\"name\":\""<<name<<"\",\"type\":\""<<type
          <<"\",\"mac\":\""<<mac<<"\",\"ip\":\""<<ip<<"\"}";
        first=false;
    };
    for (auto& h  : userHosts)    add(h->getName(),"pc",    h->getMac(), h->getIpAddress());
    for (auto& s  : userSwitches) add(s->getName(),"switch",s->getMac(),"N/A");
    for (auto& r  : userRouters)  add(r->getName(),"router",r->getMac(),r->getIpAddress());
    for (auto& sv : userServers)  add(sv->getName(),"server",sv->getMac(),sv->getIpAddress());
    ss << "]";
    return ss.str();
}

// ============================================================
// Unified CLI command parser  (mirrors the original console CLI)
// ============================================================
std::string jsRunCommand(std::string inputLine) {
    if (inputLine.empty()) return "";
    std::stringstream ss(inputLine);
    std::string cmd;
    ss >> cmd;

    // ---- help ----
    if (cmd == "help") {
        return
            "========================================================================================\n"
            "                        NETWORK CONSTRUCTOR COMMAND GUIDE\n"
            "========================================================================================\n"
            " CREATE DEVICES:\n"
            "   create_pc <name> <MAC> [IP]        create_switch <name> <MAC>\n"
            "   create_router <name> <MAC>          create_server <name> <MAC> <IP> <domain>\n"
            "   set_router_ip <router> <port> <IP> [port_MAC]\n"
            " CONNECTIONS:\n"
            "   connect <D1> <P1> <D2> <P2>        disconnect <D1> <D2>\n"
            " NETWORK:\n"
            "   show_links    show_server    start_dhcp    clear_network\n"
            "   delete_device <name>\n"
            " SCHEME SHARING (.TXT):\n"
            "   export (click 'Exporting the schema')      import (click 'Import schema')\n"
            " HOST COMMANDS:\n"
            "   <host> show_ip    <host> show_arp\n"
            "   <host> ping <IP>  <host> trace <IP>  <host> dns <domain>\n"
            " SWITCH:  <switch> show_mac\n"
            " ROUTER:  <router> show_router  <router> show_routes\n"
            "          <router> block <IP>   <router> unblock <IP>\n"
            " STATIC ROUTING:\n"
            "   add_route <router> <dest_net> <netmask> <next_hop> [port]\n"
            "   del_route <router> <dest_net>        show_routes <router>\n"
            "========================================================================================\n";
    }

    // ---- export / import commands ----
    if (cmd == "export") {
        return "[OK] To export your topology scheme, click the 'Export schema' button in the toolbar.";
    }
    if (cmd == "import") {
        return "[OK] To import a topology scheme from a .txt file, click the 'Import schema' button in the toolbar.";
    }

    // ---- create_pc ----
    if (cmd == "create_pc") {
        std::string name, mac, ip;
        ss >> name >> mac; ss >> ip;
        if (name.empty()||mac.empty()) return "[Error] Usage: create_pc <name> <MAC> [IP]";
        if (!jsCreatePc(name,mac,ip)) return "[Error] Device '"+name+"' already exists.";
        return ip.empty()
            ? "[OK] PC created: "+name+" (DHCP mode)"
            : "[OK] PC created: "+name+" (Static IP: "+ip+")";
    }

    // ---- create_switch ----
    if (cmd == "create_switch") {
        std::string name, mac; ss >> name >> mac;
        if (name.empty()||mac.empty()) return "[Error] Usage: create_switch <name> <MAC>";
        return jsCreateSwitch(name,mac) ? "[OK] Switch created: "+name : "[Error] '"+name+"' exists.";
    }

    // ---- create_router ----
    if (cmd == "create_router") {
        std::string name, mac; ss >> name >> mac;
        if (name.empty()||mac.empty()) return "[Error] Usage: create_router <name> <MAC>";
        return jsCreateRouter(name,mac) ? "[OK] Router created: "+name : "[Error] '"+name+"' exists.";
    }

    // ---- create_server ----
    if (cmd == "create_server") {
        std::string name, mac, ip, domain;
        ss >> name >> mac >> ip >> domain;
        if (name.empty()||mac.empty()||ip.empty()||domain.empty())
            return "[Error] Usage: create_server <name> <MAC> <IP> <domain>";
        return jsCreateServer(name,mac,ip,domain)
            ? "[OK] Server created: "+name+" ["+domain+" -> "+ip+"]"
            : "[Error] '"+name+"' already exists.";
    }

    // ---- set_router_ip ----
    if (cmd == "set_router_ip") {
        std::string rtr, portS, ip, mac; ss >> rtr >> portS >> ip >> mac;
        if (rtr.empty()||portS.empty()||ip.empty())
            return "[Error] Usage: set_router_ip <router> <port> <IP> [MAC]";
        int port = std::stoi(portS);
        if (mac.empty()) {
            for (auto& r : userRouters) {
                if (r->getName() == rtr) {
                    std::string bMac = r->getMac();
                    unsigned int m[6] = {0};
                    if (sscanf(bMac.c_str(), "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
                        m[5] = (m[5] + port + 1) % 256;
                        char buf[32];
                        snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
                        mac = buf;
                    } else {
                        mac = "00:50:56:00:00:01";
                    }
                    break;
                }
            }
        }
        WITH_LOG(log,
            bool ok = false;
            for (auto& r : userRouters)
                if (r->getName()==rtr) { r->configureInterface(port,ip,mac); ok=true; break; }
            if (!ok) std::cout<<"[Error] Router '"<<rtr<<"' not found.\n";
        )
        return log;
    }

    // ---- del_router_ip / delete_router_ip ----
    if (cmd == "del_router_ip" || cmd == "delete_router_ip") {
        std::string rtr, portS; ss >> rtr >> portS;
        if (rtr.empty() || portS.empty()) return "[Error] Usage: del_router_ip <router> <port>";
        int port = std::stoi(portS);
        return jsRouterDeleteInterface(rtr, port);
    }

    // ---- connect ----
    if (cmd == "connect") {
        std::string n1,p1s,n2,p2s; ss>>n1>>p1s>>n2>>p2s;
        if (n1.empty()||p1s.empty()||n2.empty()||p2s.empty())
            return "[Error] Usage: connect <D1> <P1> <D2> <P2>";
        int p1=std::stoi(p1s), p2=std::stoi(p2s);
        WITH_LOG(log, bool ok=jsConnectDevices(n1,p1,n2,p2);
            if (!ok) std::cout<<"[Error] Device not found.\n";)
        return log;
    }

    // ---- disconnect ----
    if (cmd == "disconnect") {
        std::string n1,n2; ss>>n1>>n2;
        return jsDisconnectCables(n1,n2)
            ? "[OK] Cable between "+n1+" and "+n2+" removed."
            : "[Error] Cable not found.";
    }

    // ---- show_links ----
    if (cmd == "show_links")  return jsShowLinks();
    if (cmd == "show_server") return jsShowServer();

    // ---- add_route <router> <destNet> <maskOrCidr> <nextHop> [port] ----
    if (cmd == "add_route") {
        std::string rtr, dest, maskOrCidr, nextHop, portS;
        ss >> rtr >> dest >> maskOrCidr >> nextHop >> portS;

        if (nextHop.empty() && dest.find('/') != std::string::npos) {
            size_t slash = dest.find('/');
            std::string prefix = dest.substr(slash + 1);
            dest = dest.substr(0, slash);
            nextHop = maskOrCidr;
            maskOrCidr = "/" + prefix;
        }

        if (rtr.empty() || dest.empty() || maskOrCidr.empty() || nextHop.empty()) {
            return "[Error] Usage: add_route <router> <dest_net> <netmask> <next_hop> [port]\n"
                   "       or: add_route <router> <dest_net/prefix> <next_hop> [port]";
        }
        int port = portS.empty() ? -1 : std::stoi(portS);
        return jsRouterAddRoute(rtr, dest, maskOrCidr, nextHop, port);
    }

    // ---- del_route / delete_route <router> <destNet> ----
    if (cmd == "del_route" || cmd == "delete_route") {
        std::string rtr, dest;
        ss >> rtr >> dest;
        if (rtr.empty() || dest.empty()) {
            return "[Error] Usage: del_route <router> <dest_net>";
        }
        return jsRouterDeleteRoute(rtr, dest);
    }

    // ---- show_routes <router> ----
    if (cmd == "show_routes") {
        std::string rtr; ss >> rtr;
        if (rtr.empty()) return "[Error] Usage: show_routes <router>";
        return jsRouterShowRoutes(rtr);
    }

    // ---- start_dhcp ----
    if (cmd == "start_dhcp")  return jsStartDhcp();

    // ---- clear_network ----
    if (cmd == "clear_network") {
        jsClearNetwork();
        return "[OK] Network cleared.";
    }

    // ---- delete_device ----
    if (cmd == "delete_device") {
        std::string name; ss>>name;
        return jsDeleteDevice(name)
            ? "[OK] Device '"+name+"' deleted."
            : "[Error] Device '"+name+"' not found.";
    }

    // ---- Device sub-commands: <device> <action> [param] ----
    std::string devName = cmd, sub, param;
    ss >> sub >> param;

    for (auto& pc : userHosts) {
        if (pc->getName() != devName) continue;
        if (sub=="show_ip")  return "["+devName+"] IP: "+pc->getIpAddress();
        if (sub=="show_arp") return jsHostShowArp(devName);
        if (sub=="ping")     return param.empty() ? "[Error] ping <IP>" : jsSendPing(devName,param);
        if (sub=="trace"||sub=="traceroute") return param.empty()?"[Error] trace <IP>":jsSendTraceroute(devName,param);
        if (sub=="dns")      return param.empty()?"[Error] dns <domain>":jsHostDns(devName,param);
        return "[Error] Unknown host command. Type 'help'.";
    }
    for (auto& sw : userSwitches) {
        if (sw->getName() != devName) continue;
        if (sub=="show_mac") return jsSwitchShowMac(devName);
        return "[Error] Switch supports: show_mac";
    }
    for (auto& r : userRouters) {
        if (r->getName() != devName) continue;
        if (sub=="show_router"||sub=="show_ip") return jsRouterShowRouter(devName);
        if (sub=="show_routes"||sub=="routing_table") return jsRouterShowRoutes(devName);
        if (sub=="block")   return param.empty()?"[Error] block <IP>":jsRouterBlockIp(devName,param);
        if (sub=="unblock") return param.empty()?"[Error] unblock <IP>":jsRouterUnblockIp(devName,param);
        return "[Error] Router supports: show_router, show_routes, block, unblock";
    }

    return "[Error] Command or device '"+cmd+"' not recognized. Type 'help'.";
}

// ============================================================
// Emscripten bindings
// ============================================================
EMSCRIPTEN_BINDINGS(web_net_module) {
    function("createPc",       &jsCreatePc);
    function("createSwitch",   &jsCreateSwitch);
    function("createRouter",   &jsCreateRouter);
    function("createServer",   &jsCreateServer);
    function("setRouterIp",    &jsSetRouterIp);
    function("connectDevices", &jsConnectDevices);
    function("disconnectCables",&jsDisconnectCables);
    function("deleteDevice",   &jsDeleteDevice);
    function("clearNetwork",   &jsClearNetwork);
    function("startDhcp",      &jsStartDhcp);
    function("showLinks",      &jsShowLinks);
    function("showServer",     &jsShowServer);
    function("hostShowIp",     &jsHostShowIp);
    function("hostShowArp",    &jsHostShowArp);
    function("sendPing",       &jsSendPing);
    function("sendTraceroute", &jsSendTraceroute);
    function("hostDns",        &jsHostDns);
    function("switchShowMac",  &jsSwitchShowMac);
    function("routerShowRouter",&jsRouterShowRouter);
    function("routerBlockIp",  &jsRouterBlockIp);
    function("routerUnblockIp",&jsRouterUnblockIp);
    function("routerDeleteInterface",&jsRouterDeleteInterface);
    function("routerAddRoute", &jsRouterAddRoute);
    function("routerDeleteRoute",&jsRouterDeleteRoute);
    function("routerShowRoutes",&jsRouterShowRoutes);
    function("routerGetRoutesJson",&jsRouterGetRoutesJson);
    function("getTopologyJson",&jsGetTopologyJson);
    function("getDevicesJson", &jsGetDevicesJson);
    function("runCommand",     &jsRunCommand);
    function("updateServer",   &jsUpdateServer);
    function("readLog",        &jsReadLog);
    function("clearLog",       &jsClearLog);
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    std::setlocale(LC_ALL, "");
    std::cout << "[Wasm Core] Network engine ready." << std::endl;
    return 0;
}