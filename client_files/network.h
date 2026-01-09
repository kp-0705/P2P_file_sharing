#ifndef NETWORK_H
#define NETWORK_H

#include <string>
#include <netinet/in.h>

using namespace std;

// Network connection functions
int connectToPeer(const string &peer_ip, int peer_port);
int connectToTracker(string &ip, int port, struct sockaddr_in &serv_addr);
bool aliveTracker(string &ip, int port);

#endif // NETWORK_H