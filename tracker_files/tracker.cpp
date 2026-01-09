    // tracker.cpp
    #include <arpa/inet.h>
    #include <netinet/in.h>
    #include <sys/socket.h>
    #include <unistd.h>
    #include <iostream>
    #include <map>
    #include <sstream>
    #include <string>
    #include <thread>
    #include <fcntl.h>      // open
    #include <unistd.h> 
    #include<set>
    #include <atomic>
    #include<vector>
    #include<mutex>
    #include<algorithm>
    using namespace std;
    mutex login_mtx;
    mutex users_mtx;
    mutex registerr_mtx;
    mutex groups_mtx;
    mutex ip_port_mtx;
    mutex forward_mtx; 
    atomic<bool> running{true};
    
    // Logging system variables
    string logfilename;
    mutex log_mutex;
    
    map<string, string> users;          // user_id -> password
    // map<int, string> sessions;          // client_fd -> user_id
    set<string> logged_in_users;
    struct FileRecord {
        string userid;
        string userip;
        int userport;
        string filename;
        string path;
        set<int> chunks; 
        string root_hash;              // Stores full file SHA hash
    };
    struct Group {
        string owner;
        set<string> members;
        set<string> pending;
        vector<FileRecord> files;
        
    };

    struct REGISTER_user {
        string userip; 
        int userport;
        string userid;
    };

    map<string,REGISTER_user> registerr; // key: userid
    map<string,Group> groups;
    map<int,pair<string,int>>ip_port;
    int tracker_no=0;  

    int forward_sock=-1;

    // Simple logging function without timestamps
    void log_message(const string& msg, bool also_console) {
        lock_guard<mutex> lock(log_mutex);
        
        string log_entry = msg + "\n";
        
        // Write to log file using file descriptor
        int fd = open(logfilename.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0666);
        if (fd >= 0) {
            write(fd, log_entry.c_str(), log_entry.length());
            close(fd);
        }
        
        // Print to console if requested
        if (also_console) {
            cout << log_entry;
            cout.flush();
        }
    }

    void forward_to_tracker2(const string &cmd) {
        if (forward_sock >= 0 &&!cmd.empty()) {
            string fwd_cmd=cmd+"\n";
            send(forward_sock,fwd_cmd.c_str(),fwd_cmd.size(),0);
        }
    }
    void handle_client(int client_fd) {
        string buffer;
        char ch;
        string key = "null" ;
        while (recv(client_fd,&ch,1,0)>0){
            if (ch=='\n') {
                cout<<flush;
                string data=buffer;
                istringstream temp(buffer);
                while (temp>>key);
                istringstream iss(buffer);
                string cmd;
                iss>>cmd;
                // cout<<endl;
                // cout<<"Come command: "<<cmd<<endl;
                string response="ERROR: Unknown command";
                string ip;int port;
                if (cmd=="REGISTER") {
                    forward_to_tracker2(data);
                    iss>>ip>>port;
                    response="Registered client "+ip+":"+to_string(port);
                    {
                        lock_guard<mutex> lock(ip_port_mtx);
                        ip_port[client_fd]={ip,port};
                    }
                }
                else if (cmd=="create_user"){
                    string uid,pwd;
                    iss>>uid>>pwd;
                    REGISTER_user r;
                    
                    bool exists=false;
                    {lock_guard<mutex> lock(users_mtx);
                        exists=users.count(uid);
                    }
                    if(exists){
                        response="ERROR: User already exists";
                    }else{
                        {
                            lock_guard<mutex> lock(users_mtx);
                            users[uid]=pwd;
                        }
                        response="User created";
                        // cout<<"Key:"<<key<<endl;
                        r.userid=key;

                        
                        {
                            lock_guard<mutex> lock(registerr_mtx);
                            registerr[key]=r;
                        }
                        forward_to_tracker2(data);
                    }
                }
                else if(cmd=="login"){
                    // cout<<"Login call"<<endl;
                    string uid,pwd;
                    iss>>uid>>pwd;
                    // cout<<"uid:"<<uid<<" pwd:"<<pwd<<endl;
                    bool exists=false,passok=false;
                    {lock_guard<mutex> lock(users_mtx);
                        exists=users.count(uid);
                        if(exists) passok=(users[uid]==pwd);
                    }

                    if(!exists){

                        response="ERROR: User not found";
                        // cout<<response<<endl;
                    }else if(!passok){
                        response="ERROR: Invalid password";
                        // cout<<response<<endl;
                    }else{
                        bool alreadyLogged=false;
                        {lock_guard<mutex> lock(login_mtx);
                            alreadyLogged=logged_in_users.count(uid);
                            // cout<<"alreatLogged: "<<alreadyLogged<<endl;
                            if(!alreadyLogged) logged_in_users.insert(uid);
                        }

                        if(alreadyLogged){
                            response="ERROR: User already logged in";
                        }else{
                            {lock_guard<mutex> lock(registerr_mtx);
                                // cout<<"[KEY]"<<key<<endl;
                                if(registerr.count(uid)){
                            //         {
                            // lock_guard<mutex> lock(ip_port_mtx);
                            // cout<<"key:"<<key<<endl;
                            registerr[key].userip=ip_port[client_fd].first;
                            registerr[key].userport=ip_port[client_fd].second;
                            registerr[key].userid=uid;
                            // cout<<"-:"<<"userip: "<<registerr[key].userip<<" port:"<<registerr[key].userport
                            // <<" "<<"userid"<<registerr[key].userid<<endl;
                        // }
                                } 
                            }
                            response="Login successful";
                            forward_to_tracker2(data);
                        }
                    }
                }
                else if(cmd=="logout"){
                    string uid;
                    iss>>uid;

                    bool wasLogged=false;
                    {
                        lock_guard<mutex> lock(login_mtx);
                        wasLogged=logged_in_users.count(uid);
                        if(wasLogged) {
                            logged_in_users.erase(uid);
                            log_message("User logged out: "+uid,false);
                        } else {
                            response="ERROR: Not logged in";
                        }
                    }

                    if(wasLogged) {
                                                // Remove user's shared files from all groups
                        {
                            lock_guard<mutex> lock(groups_mtx);
                            for(auto& g : groups) {
                                Group& group = g.second;
                                // Simple loop to remove files by this user
                                for(int i = group.files.size() - 1; i >= 0; i--) {
                                    if(group.files[i].userid == uid) {
                                        group.files.erase(group.files.begin() + i);
                                    }
                                }
                            }
                        }
                        
                        // Remove from register (optional - keeps user account but clears session)
                        {
                            lock_guard<mutex> lock(registerr_mtx);
                            if(registerr.count(key)) {
                                log_message("Cleared session data for user: "+uid,false);
                            }
                        }
                        
                        response="Logged out successfully";
                        forward_to_tracker2(data);  // sync logout with tracker2
                        log_message("User "+uid+" logged out and all shared files removed",false);
                    }
                }
                else if(cmd=="create_group"){
                    string gid;
                    iss>>gid;
                    
                    {
                        bool login=false;
                        {lock_guard<mutex> lock(login_mtx);
                            login=logged_in_users.count(key);
                            if(!login) response="ERROR: You First login";
                        }
                        if(login){
                            {
                                lock_guard<mutex> lock(groups_mtx);
                                if(groups.count(gid)){
                                    response="ERROR: Group already exists";
                                }else{
                                    string uid=registerr[key].userid;
                                    Group g;
                                    g.owner=uid;
                                    g.members.insert(uid);
                                    groups[gid]=g;
                                    response="Group "+gid+" created by "+uid;
                                    forward_to_tracker2(data);
                                }
                            }
                        }
                    }
                }
                else if(cmd=="join_group"){
                    string gid;
                    iss>>gid;
                    // Check if user is logged in
                    {
                        bool login=false;
                        {lock_guard<mutex> lock(login_mtx);
                            login=logged_in_users.count(key);
                            if(!login) response="ERROR: You First login";
                        }
                        if(login){
                            {
                                lock_guard<mutex> lock(groups_mtx);
                                if(!groups.count(gid)){
                                    response="ERROR: Group does not exist";
                                }else{
                                    string uid=registerr[key].userid;

                                    // Check if user is owner
                                    if(groups[gid].owner==uid){
                                        response="You are the owner of group "+gid;
                                    }
                                    // Check if user is already a member
                                    else if(groups[gid].members.count(uid)){
                                        response="You are already a member of group "+gid;
                                    }
                                    else{
                                        groups[gid].pending.insert(uid);
                                        response="Join request sent for group "+gid;
                                        forward_to_tracker2(data);
                                    }
                                }
                            }
                        }
                    }
                }            
                else if(cmd=="leave_group"){
                    string gid;
                    iss>>gid;

                    {
                        bool login=false;
                        {lock_guard<mutex> lock(login_mtx);
                            login=logged_in_users.count(key);
                            if(!login) response="ERROR: You First login";
                        }
                        if(login){
                            {
                                lock_guard<mutex> lock(groups_mtx);
                                if(!groups.count(gid)){
                                    response="ERROR: Group does not exist";
                                }else{
                                    string uid=registerr[key].userid;
                                    Group &g=groups[gid];
                                    forward_to_tracker2(data);
                                    // Remove user from members and pending
                                    g.members.erase(uid);
                                    g.pending.erase(uid);

                                    // If the leaving user was the owner
                                    if(g.owner==uid){
                                        if(!g.members.empty()){
                                            g.owner=*g.members.begin();  // assign ownership to the first remaining member
                                        }else{
                                            g.owner=""; // no members left
                                        }
                                    }
                                    forward_to_tracker2(data);
                                    // Check if group has no members left
                                    if(g.members.empty()){
                                        groups.erase(gid);
                                        response="Left group "+gid+". Group deleted as no members remain.";
                                    }else{
                                        response="Left group "+gid+". Current group admin: "+g.owner;
                                    }
                                }
                            }
                        }
                    }
                }
                else if (cmd=="accept_request") {
                    forward_to_tracker2(data);
                    string gid,uid_to_accept;
                    iss>>gid>>uid_to_accept;
                    bool login=false;
                        {lock_guard<mutex> lock(login_mtx);
                            cout<<"Key:"<<key<<endl;
                            login=logged_in_users.count(key);
                            cout<<"login:"<<login<<endl;
                            if(!login) response="ERROR: You First login";
                        }
                    if(!login){ 
                        response = "ERROR: You must login first";
                    }else if (!groups.count(gid)) {
                        response = "ERROR: Group does not exist";
                    }else{
                        string uid=registerr[key].userid;
                        cout<<"Owner:"<<groups[gid].owner<<" uid:"<<uid<<endl;
                        if (groups[gid].owner!=uid) {
                            response = "ERROR: Only owner can accept requests";
                        }else if(groups[gid].members.count(uid_to_accept)) {
                            response = "ERROR: User already a member";
                        }else if(!groups[gid].pending.count(uid_to_accept)) {
                            response = "ERROR: User has not requested to join";
                        }else{
                            groups[gid].members.insert(uid_to_accept);
                            groups[gid].pending.erase(uid_to_accept);
                            response = "User " + uid_to_accept + " accepted into group " + gid;
                        }
                    }
                }
                else if(cmd=="list_requests"){
                    string gid;
                    iss>>gid;
                    
                    bool login=false;
                    {lock_guard<mutex> lock(login_mtx);
                        login=logged_in_users.count(key);
                        if(!login) response="ERROR: You First login";
                    }
                    if(login){
                    
                        {
                            lock_guard<mutex> lock(groups_mtx);
                            if(!groups.count(gid)){
                                cout<<"hello"<<endl;
                                response="ERROR: Group does not exist";
                            }else{
                                string uid=registerr[key].userid;
                                cout<<"Owner:"<<groups[gid].owner<<" uid:"<<uid<<endl;
                                if(groups[gid].owner!=uid){
                                    response="ERROR: Only owner can see pending requests";
                                }else if(groups[gid].pending.empty()){
                                    response="No pending requests";
                                }else{
                                    response="";
                                    for(auto &u:groups[gid].pending) response+=u+" ";
                                }
                            }
                        }
                    }
                    
                }
                else if(cmd=="list_groups"){
                    bool login=false;
                        {lock_guard<mutex> lock(login_mtx);
                            login=logged_in_users.count(key);
                            if(!login) response="ERROR: You First login";
                        }
                        if(login){
                            lock_guard<mutex>lock(groups_mtx);  // protect shared map
                            if (groups.empty()) {
                                response="No groups available";
                            } else {
                                response="Available groups:";
                                for (auto &g:groups) {
                                    response += g.first + " ";   // g.first is group ID
                                }
                            }
                        }
                    
                }
                else if(cmd=="upload_file"){
                    forward_to_tracker2(data);
                    // Parse command: upload_file <gid> <filepath> <chunk_num> <userid> [root_hash]
                    string gid, filepath, userid_from_cmd, root_hash;
                    int chunk_num;
                    iss >> gid >> filepath >> chunk_num >> userid_from_cmd;
                    // Check if root_hash is provided (for first chunk)
                    if (iss >> root_hash) {
                        log_message("upload command come from: " + userid_from_cmd + " Chunk: " + to_string(chunk_num) + " with root_hash", false);
                        } else {
                            log_message("upload command come from: " + userid_from_cmd + " Chunk: " + to_string(chunk_num), false);    }
                    string logged_in_user = userid_from_cmd;

                    // Perform checks
                    if(!logged_in_users.count(userid_from_cmd)){
                        response="ERROR: You must be logged in.";
                    } else {
                        string filename;
                        size_t pos = filepath.find_last_of("/\\");
                        filename = (pos != string::npos) ? filepath.substr(pos + 1) : filepath;

                        lock_guard<mutex> lock(groups_mtx);
                        
                        // Find the right group
                        if(groups.count(gid)){
                            // --- Logic to find-or-create the FileRecord ---
                            bool record_found = false;
                            // Search for an existing record for this user and this file
                            for(FileRecord &rec : groups[gid].files){
                                if(rec.filename == filename && rec.userid == logged_in_user){
                                    // Found it! Just add the new chunk number.
                                    rec.chunks.insert(chunk_num);
                                    
                                    record_found = true;
                                    break;
                                }
                            }

                            // If no record was found, create a new one
                            if(!record_found){
                                FileRecord frec;
                                {
                                    lock_guard<mutex> lock(registerr_mtx);
                                    frec.userid = logged_in_user;
                                    frec.userip = registerr[logged_in_user].userip;
                                    frec.userport = registerr[logged_in_user].userport;
                                }
                                frec.filename = filename;
                                frec.path = filepath;
                                frec.chunks.insert(chunk_num); // Add the first chunk
                                frec.root_hash = root_hash;    // Store root_hash if provided
                                
                                groups[gid].files.push_back(frec); // Add the new record to the group
                            }
                            response = "Chunk " + to_string(chunk_num) + " for '" + filename + "' registered.";

                        } else {
                            response = "ERROR: Group does not exist.";
                        }
                    }
                }
                else if (cmd=="getSHA") {
                    // Parse command: getSHA <gid> <filepath> <userid>
                    string gid, filepath, userid_from_cmd;
                    iss >> gid >> filepath >> userid_from_cmd;
                    
                    cout << "getSHA request from: " << userid_from_cmd << " for file: " << filepath << " in group: " << gid << endl;
                    
                    // Check if user is logged in
                    if (!logged_in_users.count(userid_from_cmd)) {
                        response = "ERROR: You must be logged in.";
                    } else {
                        string filename;
                        size_t pos = filepath.find_last_of("/\\");
                        filename = (pos != string::npos) ? filepath.substr(pos + 1) : filepath;
                        
                        lock_guard<mutex> lock(groups_mtx);
                        
                        // Check if group exists
                        if (groups.count(gid)) {
                            // Find the file record with root_hash
                            bool found = false;
                            for (const FileRecord& rec : groups[gid].files) {
                                if (rec.filename == filename && !rec.root_hash.empty()) {
                                    response = rec.root_hash;
                                    found = true;
                                    break;
                                }
                            }
                            
                            if (!found) {
                                response = "ERROR: File not found or SHA not available.";
                            }
                        } else {
                            response = "ERROR: Group does not exist.";
                        }
                    }
                }
                else if (cmd=="list_files") {
                    string gid;
                    iss >> gid;

                    //Check if user is logged in
                    if (!logged_in_users.count(key)) {
                        response="ERROR: You must login first";
                    }
                    //Check if group exists
                    else if(!groups.count(gid)) {
                        response="ERROR: Group does not exist";
                    }
                    //Check if user is a member of the group
                    else if (!groups[gid].members.count(key)) {
                        response="ERROR: You are not a member of this group";
                    }
                    else {
                        // List all files in the group
                        if(groups[gid].files.empty()) {
                            response = "No files shared in group " + gid;
                        }else {
                            string str="";
                            str=str+"Files in group "+gid+"-";
                            for (const auto &fr:groups[gid].files) {
                                str=str+fr.filename+" "+fr.userid+" "+fr.userip+":"+to_string(fr.userport)+"-";
                            }
                            // cout<<"String:"<<str<<endl;
                            response = str;
                        }
                    }
                }
                else if(cmd=="download_file"){
                    string gid,filename,dest_path;
                    iss>>gid>>filename>>dest_path;

                    //Check if user is logged in
                    if(!logged_in_users.count(key)){
                        response="ERROR: You must login first";
                    } 
                    //Check if group exists
                    else if(!groups.count(gid)){
                        response = "ERROR: Group does not exist";
                    } 
                    //Check if user is a member
                    else if(!groups[gid].members.count(key)){
                        response = "ERROR: You are not a member of this group";
                    } 
                    else {
                        // Search for the file in group's files
                        vector<FileRecord> owners;
                        for (const auto &fr : groups[gid].files){
                            if (fr.filename == filename) {
                                owners.push_back(fr);
                            }
                        }
                        if(owners.empty()){
                            response="ERROR: File '" + filename + "' not found in group " + gid;
                        } else {
                            ostringstream oss;
                            for (const auto &fr : owners) {
                                // Only return currently logged in users
                                if (logged_in_users.count(fr.userid)) {
                                    
                                    // ---> START: NEW CODE TO FORMAT THE CHUNK LIST <---
                                    stringstream chunk_ss;
                                    if (!fr.chunks.empty()) {
                                        // Convert the set of chunk numbers to a comma-separated string
                                        for (auto it = fr.chunks.begin(); it != fr.chunks.end(); ++it) {
                                            chunk_ss << *it;
                                            if (next(it) != fr.chunks.end()) {
                                                chunk_ss << ","; // Add a comma between numbers
                                            }
                                        }
                                    }
                                    // ---> END: NEW CODE <---
                                    
                                    // Append all info, including the new chunk list string, to the response
                                    oss << fr.userip << "%" << fr.userport << "%" << fr.path << "%" << dest_path << "%" << chunk_ss.str() << "%";
                                }
                            }
                            response = oss.str();
                            if (response.empty())
                                response = "No currently logged in users have this file.";
                        }
                    }
                }   
                else if (cmd == "stop_share") {
                    string gid, filename;
                    iss >> gid >> filename;

                    // --- Check login ---
                    if (!logged_in_users.count(key)) {
                        response = "ERROR: You must login first";
                    }
                    else if (!groups.count(gid)) {
                        response = "ERROR: Group does not exist";
                    }
                    else if (!groups[gid].members.count(registerr[key].userid)) {
                        response = "ERROR: You are not a member of group " + gid;
                    }
                    else {
                        string uid = key;
                        Group &g = groups[gid];

                        bool removed = false;
                        for (auto it = g.files.begin(); it != g.files.end(); ) {
                            if (it->filename == filename && it->userid == uid) {
                                it = g.files.erase(it);   // erase the file record
                                removed = true;
                            } else {
                                ++it;
                            }
                        }

                        if (removed) {
                            response = "Stopped sharing file: " + filename + " in group " + gid;
                            forward_to_tracker2(data);  // sync with tracker2
                        } else {
                            response = "ERROR: File " + filename + " not found in your shared list.";
                        }
                    }
                }
                
                response.push_back('\n');
                // cout<<"response:"<<response<<endl;
                send(client_fd, response.c_str(), response.size(), 0);
                buffer.clear();
            }else{
                buffer.push_back(ch);
            }        
        }
        close(client_fd);
    }
    void console_thread() {
        string line;
        while (running&&getline(cin, line)) {
            if (line=="quit") {
                cout<<"[Tracker] Shutting down..."<<endl;
                running=false;
                break;
            }
        }
    }

    int main(int argc,char** argv) {
        if (argc<3){
            cerr<<"Usage: "<<argv[0]<<" tracker_info.txt tracker_no\n";
            return 1;
        }

        string tracker_file=argv[1];
        tracker_no=stoi(argv[2]); // 1 or 2
        
        // Set up log filename and reset log file
        logfilename = "tracker_" + to_string(tracker_no) + ".log";
        
        // Reset log file by opening in write mode (truncates existing file)
        int log_fd = open(logfilename.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (log_fd >= 0) {
            close(log_fd);
        }
        
        log_message("Tracker " + to_string(tracker_no) + " starting up...", true);

        int fd = open(tracker_file.c_str(), O_RDONLY);
        if (fd < 0) {
            cerr << "Error: cannot open " << tracker_file << "\n";
            return 1;
        }
        char buffer[256];
        ssize_t bytesRead = read(fd, buffer, sizeof(buffer) - 1);
        if (bytesRead < 0) {
            cerr << "Error: cannot read " << tracker_file << "\n";
            close(fd);
            return 1;
        }
        buffer[bytesRead] = '\0'; // Null terminate

        close(fd);

        string ip1, ip2;
        int port1, port2;

        istringstream iss(buffer);
        iss >> ip1 >> port1 >> ip2 >> port2;
        string ip;
        int port;
        cout<<"Tracker no:"<<tracker_no<<endl;
        if (tracker_no==1) {
            ip = ip1; 
            port = port1;
            cout<<ip<<" "<<port<<endl;
            cout<<flush;
        } else if (tracker_no == 2) {
            ip=ip2; 
            port=port2;
            cout<<ip<<" "<<port;
        } else {
            cerr << "Invalid tracker_no. Must be 1 or 2.\n";
            return 1;
        }

        //Forwarding socket setup for Tracker 1
        if (tracker_no==1){
            cout<<"inside tracker if"<<endl;
            cout<<flush;
            forward_sock=socket(AF_INET, SOCK_STREAM, 0);
            if (forward_sock>=0) {
                cout<<"Soket created:"<<endl;
                cout<<flush;
                sockaddr_in faddr{};
                faddr.sin_family=AF_INET;
                faddr.sin_port=htons(port2); // Tracker 2 port
                if (inet_pton(AF_INET, ip2.c_str(), &faddr.sin_addr) <= 0) {
                    perror("Invalid Tracker 2 IP");
                } else if (connect(forward_sock, (struct sockaddr*)&faddr, sizeof(faddr)) < 0) {
                    perror("Forward connect failed to Tracker 2");
                    close(forward_sock);
                    forward_sock = -1;
                } else {
                    cout << "[Tracker 1] Successfully connected to Tracker 2 at " << ip2 << ":" << port2 << endl;
                }
            }
        }
        //create server socket 
        int server_fd=socket(AF_INET, SOCK_STREAM, 0);
        if (server_fd<0){
            perror("Socket creation failed"); 
            return 1; 
        }
        int opt=1;
        if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
            perror("setsockopt failed");
            close(server_fd);
            return 1;
        }

        sockaddr_in addr{};
        addr.sin_family=AF_INET;
        addr.sin_port=htons(port);
        // addr.sin_addr.s_addr = INADDR_ANY;
        if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) <= 0) {
            perror("Invalid IP address");
            close(server_fd);
            return 1;
        }

        if (bind(server_fd,(sockaddr*)&addr,sizeof(addr))< 0){
            if(errno==EADDRINUSE){
                cerr<<"Error: Port "<< port<<" is already in use."<<endl;
            }else{
                perror("Bind failed");
            }
            close(server_fd);
            return 1;
        }

        if(listen(server_fd,10)< 0) {
            perror("Listen failed");
            close(server_fd);
            return 1;
        }

        cout << "[Tracker " << tracker_no << "] Running on " << ip << ":" << port << endl;

        thread(console_thread).detach();

        while (running) {
            int client_fd=accept(server_fd,nullptr,nullptr);
            if (client_fd<0)continue;
            thread(handle_client,client_fd).detach();
        }

        if (forward_sock>=0)close(forward_sock);
        close(server_fd);
        cout << "[Tracker " << tracker_no << "] Terminated." << endl;
        return 0;
    }
