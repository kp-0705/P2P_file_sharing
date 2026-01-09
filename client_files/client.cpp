// client.cpp
// Usage: ./client <ClientIP>:<ClientPORT> tracker_info.txt
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <errno.h>
#include <cstring>
#include <thread>
#include <algorithm> 
#include <sys/stat.h>
#include <sys/stat.h>
#include <fcntl.h>      
#include<set>
#include<map>
#include "utils.h"
#include "network.h"
#include "local_file_info.h"
#include "download_module.h"
#include "sha_utils.h"
#include "peer_handler.h"
#include "upload_handler.h"
#include <openssl/sha.h>
#include <iomanip>
#include <mutex>
#include <queue>
#include <condition_variable>
#include <functional>
#include "local_file_info.h"  
#include "download_module.h"  
#include <csignal>

using namespace std;
int active_threads = 0;       
int max_threads = 10;        
mutex thread_counter_mutex;  
queue<int> waiting_peers;    
mutex waiting_queue_mutex;   
mutex client_files_mutex;
string logfilename;
mutex log_mutex;
int max_waiting = 1000;      
int currentTracker = 1;
int sock1 = -1, sock2 = -1;
int sock;
extern const int CHUNK_SIZE; 
map<string, LocalFileInfo> client_shared_files;
bool exit_flag = false;
void handle_sigint(int) {
    exit_flag = true;
}
// Forward declaration to fix compilation issue
void calldownload(const string& cmd_line,const string& tracker_response,string user_id);

int main(int argc,char** argv){
    signal(SIGINT, handle_sigint);
    if (argc<3) {
        cerr<<"Usage: "<<argv[0]<<" <ClientIP>:<ClientPORT> tracker_info.txt\n";
        return 1;
    }
    string clientport=argv[1];
    size_t pos=clientport.find(':');
    if (pos==string::npos) {
        cerr<<"Invalid client format, use <IP>:<PORT>\n";
        return 1;
    }
    string clientip=clientport.substr(0, pos);
    int client_port=stoi(clientport.substr(pos + 1));
    logfilename = "client_" + clientip + "_" +to_string(client_port) + ".log";
    
    // Set log filename and clear the log file at start of process
    set_log_filename(logfilename);
    int fd=open(argv[2],O_RDONLY);
    if (fd<0){
        perror("open");
        return 1;
    }
    char buf[1024];
    ssize_t bytesRead=read(fd,buf,sizeof(buf)-1);
    if (bytesRead<0){
        perror("read");
        close(fd);
        return 1;
    }
    buf[bytesRead]='\0'; // null terminate
    close(fd);
    string tracker_ip1,tracker_ip2;
    int tracker_port1,tracker_port2;
    stringstream ss(buf);
    ss>>tracker_ip1>>tracker_port1>>tracker_ip2>>tracker_port2;
    thread(peerListener, client_port).detach();
    struct sockaddr_in serv_addr{};    
    sock1 = connectToTracker(tracker_ip1, tracker_port1, serv_addr);
    sock=sock1;

    if (sock>=0){
        currentTracker=1;
        log_message("Connected to Tracker 1\n");
        // Register client on Tracker 1
        string regmsg="REGISTER "+clientip+" "+to_string(client_port)+"\n";
        
        send(sock,regmsg.c_str(),regmsg.size(),0);
        currentTracker=1;
    } else {
        // Tracker 1 unreachable then try Tracker 2
        cerr<<"Tracker 1 unreachable. Trying Tracker 2...\n";
        sock2=connectToTracker(tracker_ip2,tracker_port2,serv_addr);
        sock=sock2;
        if (sock2>=0){
            currentTracker=2;
            sock1=-1; // Mark Tracker 1 as unavailable
            
            log_message("Connected to Tracker 2\n");
            // Register client on Tracker 2
            string regmsg="REGISTER "+clientip+" "+to_string(client_port)+"\n";
            send(sock2,regmsg.c_str(),regmsg.size(),0);
        } else {
            cerr<<"Tracker 2 also unreachable. Exiting...\n";
            return -1;
        }
        currentTracker=2;
    }
    // receive initial response from tracker 
    string resp;
    char ch;
    while(recv(sock,&ch,1,0)>0){
        if (ch=='\n')break;
        cout<<ch;
        resp.push_back(ch);
    }
    string userid;
    string line;
    bool creat_user=true;
    bool download_command=false;
    bool upload_command=false;
    bool loginflag=false;
    while(true){
        
        if(exit_flag) {
            string temp = "logout " + userid + "\n";
            // loginflag=false;
            send(sock, temp.c_str(), temp.size(), 0);
            break;
        }
        cout<<">> ";
        if(!getline(cin,line)){
            break;
        } 
        if (line.empty()){
            continue;
        }
        if (line == "exit"){
            string temp="logout "+userid+"\n";
            send(sock,temp.c_str(),temp.size(),0);                                
            break;
        } 
        download_command=false;
        upload_command=false;
        istringstream iss(line);
        string cmdd;
        iss>>cmdd;
        int count=0;
        if(cmdd=="create_user") {
            iss>>userid ;
            int temp;
            count++;
            while(iss>>temp)
            {   
                count++;
            }
            if(count!=2){
                cout<<"enter Create username password"<<endl;
                
                continue;
            }    
            creat_user=false;  
        }
        else if(cmdd=="download_file"){
            download_command=true;
        }
        else if(cmdd=="upload_file"){
            upload_command=true;
        }  
           
            // Check if current tracker is alive
        if (currentTracker==1&&!aliveTracker(tracker_ip1,tracker_port1)) {
            
            log_message("Tracker 1 down Connecting to Tracker 2\n");
            sock2=connectToTracker(tracker_ip2,tracker_port2,serv_addr);
            // cout<<"Sock2:"<<sock2<<endl;
            if(sock2<0) {
                cerr<< "Tracker 2 unreachable. Exiting\n";
                exit(EXIT_FAILURE); 
                break;
            }
            sock1=-1;
            sock=sock2;
            currentTracker=2;
            log_message("Tracker change to 2");            
        }
        if(currentTracker==2 && !aliveTracker(tracker_ip2,tracker_port2)){            
            log_message("Tracker 2 is down");
            exit(EXIT_FAILURE); 
        }
        // Send command to active tracker only
        int sock;
        if(currentTracker==1) {
            sock=sock1;
        }else{
            sock=sock2;
        }
        string cmd;
        if(sock>=0){
            if(upload_command){
                handle_upload_command(sock,line,userid);
                continue;
            }else{  
                
                if(cmdd=="login" && loginflag==false){
                    string tempuser;
                    iss>>tempuser;
                    userid=tempuser;
                    line=line+" "+tempuser;
                    cmd = line + "\n";
                    
                    send(sock,cmd.c_str(),cmd.size(),0); 
                    
                }else if(cmdd=="login" && loginflag==true){
                   cout<<userid<<" Alreay login "<<endl;
                   continue; 
                } 
                else{
                    line = line+" "+userid;
                    cmd = line + "\n";
                    send(sock,cmd.c_str(),cmd.size(),0);                                
                }                
            }
        }
        // Receive response
        string response;
        char c;
        while(true){
            int r=recv(sock,&c,1,0);
            if(r<=0) break;  
            
            if(c=='\n'){ 
                response.push_back('$'); 
                break; 
            }
            response.push_back(c);
        }
        if(cmdd=="login"){
           
            if(response.find("Login successful") != string::npos){
                loginflag=true;
            }else{
                loginflag=false;
            }

        }else if(cmdd=="logout"){
            if(response.find("Logged out successfully") != string::npos)
                loginflag=false;
            
        }
        
        int i = 0;
        while(!download_command && i<(int)response.size() && response[i]!='$') {
            if (response[i]=='-')cout<<endl;
            else cout<<response[i];
            i++;
        }
        if(download_command){
            thread(calldownload, line, response, userid).detach();
        }
        cout<<endl;
    }
    if(sock1>=0)close(sock1);
    if (sock2>=0)close(sock2);
    return 0;
}
