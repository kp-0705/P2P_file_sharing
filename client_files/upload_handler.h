#ifndef UPLOAD_HANDLER_H
#define UPLOAD_HANDLER_H

#include <string>

using namespace std;

// Upload command handling
void handle_upload_command(int sock, const string& line, string userid);

#endif // UPLOAD_HANDLER_H