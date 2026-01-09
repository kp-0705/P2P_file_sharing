#ifndef PEER_HANDLER_H
#define PEER_HANDLER_H

// Peer handling functions
void handlePeer(int peer_fd);
void peerListener(int listen_port);
void handle_peer_safe(int peer_fd);

#endif // PEER_HANDLER_H