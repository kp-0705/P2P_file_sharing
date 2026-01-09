#include "peer_handler.h"
#include "utils.h"
#include "local_file_info.h"
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <iostream>
#include <sstream>
#include <sys/stat.h>
#include <fcntl.h>
#include <thread>
#include <mutex>
#include <queue>

using namespace std;

#include "sha_utils.h" // For CHUNK_SIZE

// External variables (defined in client.cpp)
extern int active_threads;
extern int max_threads;
extern mutex thread_counter_mutex;
extern queue<int> waiting_peers;
extern mutex waiting_queue_mutex;
extern int max_waiting;
extern mutex client_files_mutex;
extern map<string, LocalFileInfo> client_shared_files;

void handlePeer(int peer_fd){  
    try {
        char buffer[1024];
    int n=recv(peer_fd,buffer,sizeof(buffer)-1,0);
    if (n<=0) {
        close(peer_fd);
        return;
    }
    buffer[n]='\0';
    string request(buffer);

    istringstream iss(request);
    string filepath;
    int chunk_num;
    if (!(iss>>filepath>>chunk_num)) {
        string err="ERROR: Invalid request format. Use: get_chunk <filepath> <chunk_num>\n";
        send(peer_fd,err.c_str(),err.size(),0);
        close(peer_fd);
        return;
    }

    struct stat st;
    if (stat(filepath.c_str(),&st)!=0) {
        string err="ERROR: File not found\n";
        send(peer_fd,err.c_str(),err.size(),0);
        close(peer_fd);
        return;
    }
    int fd=open(filepath.c_str(),O_RDONLY);
    if (fd<0) {
        string err="ERROR: Unable to open file\n";
        send(peer_fd,err.c_str(),err.size(),0);
        close(peer_fd);
        return;
    }

    off_t offset=(chunk_num-1)*CHUNK_SIZE;
    if (lseek(fd,offset,SEEK_SET)<0) {
        string err="ERROR: Invalid chunk number or seek failed\n";
        send(peer_fd,err.c_str(),err.size(),0);
        close(fd);
        close(peer_fd);
        return;
    }
    char chunk_buffer[CHUNK_SIZE];
    ssize_t bytesRead=read(fd,chunk_buffer,sizeof(chunk_buffer));
    if (bytesRead<=0) {
        // nothing to send
        close(fd);
        close(peer_fd);
        return;
    }

    // Safely read the stored hash under mutex
    string hash_string;
    {
        lock_guard<mutex> lg(client_files_mutex);
        auto it=client_shared_files.find(get_filename(filepath));
        if (it!=client_shared_files.end()) {
            auto it2=it->second.chunk_hashes.find(chunk_num);
            if (it2!=it->second.chunk_hashes.end()) hash_string=it2->second;
        }
    }

    // Send hash + newline delimiter
    string hash_line=hash_string+"\n";
    ssize_t to_send=hash_line.size();
    const char *p=hash_line.c_str();
    while (to_send>0) {
        ssize_t s=send(peer_fd,p,to_send,0);
        if (s<=0) { break; }
        p+=s;
        to_send-=s;
    }

    // Then send chunk data (use loop to ensure all bytes are sent)
    to_send=bytesRead;
    p=chunk_buffer;
    while (to_send>0) {
        ssize_t s=send(peer_fd,p,to_send,0);
        if (s<=0) break;
        p+=s;
        to_send-=s;
    }

    close(fd);
    close(peer_fd);
    } catch (...) {
        // If any error occurs, just close the connection gracefully
        close(peer_fd);
    }
}

void handle_peer_safe(int peer_fd) {
    {
        lock_guard<mutex> lock(thread_counter_mutex);
        active_threads++;
        // cout << "[Thread Start] Active threads: " << active_threads << " | Thread ID: " << this_thread::get_id() << endl;
    }
    
    handlePeer(peer_fd);  // Do the actual work
    
    // When thread finishes, check if there are waiting peers
    {
        lock_guard<mutex> lock(thread_counter_mutex);
        active_threads--;
        // cout << "[Thread End] Active threads: " << active_threads << " | Thread ID: " << this_thread::get_id() << endl;
    }
    
    // Check if we can process a waiting peer
    int next_peer=-1;
    {
        lock_guard<mutex> lock(waiting_queue_mutex);
        if (!waiting_peers.empty()) {
            next_peer=waiting_peers.front();
            waiting_peers.pop();
            cout<<"Processing waiting peer. Queue size: "<<waiting_peers.size()<<endl;
        }
    }
    
    // If we found a waiting peer, handle it
    if (next_peer!=-1) {
        // Check if we can still create threads
        {
            lock_guard<mutex> lock(thread_counter_mutex);
            if (active_threads<max_threads) {
                thread(handle_peer_safe,next_peer).detach();
            } else {
                // Put it back in queue if we're still at limit
                lock_guard<mutex> lock2(waiting_queue_mutex);
                waiting_peers.push(next_peer);
            }
        }
    }
}

void peerListener(int listen_port) {
    int server_fd=socket(AF_INET,SOCK_STREAM,0);
    if (server_fd<0){ 
        perror("Socket creation failed"); 
        return; 
    }
    int opt=1;
    setsockopt(server_fd,SOL_SOCKET,SO_REUSEADDR,&opt,sizeof(opt));
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_port=htons(listen_port);
    addr.sin_addr.s_addr=INADDR_ANY;

    if (bind(server_fd,(struct sockaddr*)&addr,sizeof(addr))<0){
        perror("Bind failed"); 
        close(server_fd); 
        return;
    }
    if(listen(server_fd,10)<0){ 
        perror("Listen failed"); 
        close(server_fd); 
        return; 
    }
    // cout<<"PeerListener running on port "<<listen_port<<endl;
    while(true){
        int peer_fd=accept(server_fd,nullptr,nullptr);
        if (peer_fd<0)continue;
        
        // SIMPLE WAY - Check if we can create more threads
        {
            lock_guard<mutex> lock(thread_counter_mutex);
            if (active_threads<max_threads) {
                // Create thread to handle peer safely
                thread(handle_peer_safe,peer_fd).detach();
            } else {
                // Try to add to waiting queue instead of closing
                {
                    lock_guard<mutex> lock2(waiting_queue_mutex);
                    if (waiting_peers.size()<(size_t)max_waiting) {
                        waiting_peers.push(peer_fd);
                        cout<<"Max threads reached! Added to queue. Queue size: "<<waiting_peers.size()<<endl;
                    } else {
                        cout<<"Queue full! Closing connection."<<endl;
                        close(peer_fd);  // Close only if queue is also full
                    }
                }
            }
        }
    }
    close(server_fd);
}