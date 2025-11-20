#include "common.h"
#include <ifaddrs.h>
#include <netdb.h>
#include <signal.h>
#include <sys/time.h>
#include <ctype.h>
#include <errno.h>
#include <ifaddrs.h>
#include <netdb.h>

#define NM_IP "127.0.0.1"  // Default, can be overridden with NM_IP environment variable
// NM_PORT is now defined in common.h, can be overridden with NM_PORT environment variable
#define SESSION_TIMEOUT 300  // 5 minutes
#define KEEPALIVE_INTERVAL 60 // 1 minute

typedef struct {
    char username[MAX_USERNAME];
    char nm_ip[INET_ADDRSTRLEN];
    int nm_port;
    time_t last_activity;
    int session_active;
} Client;

Client client;

// Session timeout handler
void check_session_timeout() {
    time_t now = time(NULL);
    if(client.session_active && difftime(now, client.last_activity) > SESSION_TIMEOUT) {
        printf("\n⚠️  Session timeout due to inactivity. Please reconnect.\n");
        client.session_active = 0;
    }
}

// Update activity timestamp
void update_activity() {
    client.last_activity = time(NULL);
    client.session_active = 1;
}

// Validate filename
int validate_filename(const char *filename) {
    if(strlen(filename) == 0) {
        printf("Error: Filename cannot be empty\n");
        return 0;
    }

    if(strlen(filename) >= MAX_FILENAME) {
        printf("Error: Filename too long (max %d characters)\n", MAX_FILENAME - 1);
        return 0;
    }

    // Check for invalid characters (allow '/' for folder paths)
    const char *invalid_chars = "\\:*?\"<>|";
    for(int i = 0; filename[i] != '\0'; i++) {
        if(strchr(invalid_chars, filename[i])) {
            printf("Error: Filename contains invalid character: '%c'\n", filename[i]);
            return 0;
        }
    }

    // Validate folder path format if '/' is present
    if(strchr(filename, '/')) {
        // Cannot start or end with '/'
        if(filename[0] == '/' || filename[strlen(filename) - 1] == '/') {
            printf("Error: Filename cannot start or end with '/'\n");
            return 0;
        }
        // Cannot have consecutive slashes
        for(int i = 0; filename[i + 1] != '\0'; i++) {
            if(filename[i] == '/' && filename[i + 1] == '/') {
                printf("Error: Filename cannot contain consecutive slashes '//'\n");
                return 0;
            }
        }
        // Extract actual filename (after last '/')
        const char *actual_filename = strrchr(filename, '/') + 1;
        if(strlen(actual_filename) == 0) {
            printf("Error: Filename part cannot be empty\n");
            return 0;
        }
        // Validate actual filename part doesn't contain invalid chars
        for(int i = 0; actual_filename[i] != '\0'; i++) {
            if(strchr(invalid_chars, actual_filename[i])) {
                printf("Error: Filename part contains invalid character: '%c'\n", actual_filename[i]);
                return 0;
            }
        }
    }

    return 1;
}

// Validate username
int validate_username(const char *username) {
    if(strlen(username) == 0) {
        printf("Error: Username cannot be empty\n");
        return 0;
    }

    if(strlen(username) >= MAX_USERNAME) {
        printf("Error: Username too long (max %d characters)\n", MAX_USERNAME - 1);
        return 0;
    }

    // Username should be alphanumeric
    for(int i = 0; username[i] != '\0'; i++) {
        if(!isalnum(username[i]) && username[i] != '_' && username[i] != '-') {
            printf("Error: Username can only contain letters, numbers, underscore, and hyphen\n");
            return 0;
        }
    }

    return 1;
}

// Get the actual IP address of this client machine from a connected socket
// This gets the IP that was actually used for the connection
void get_client_ip_from_socket(int sock, char *client_ip, size_t ip_len) {
    // Strategy 3: Check environment variable override first
    char *env_ip = getenv("CLIENT_IP");
    if(env_ip && strlen(env_ip) > 0) {
        strncpy(client_ip, env_ip, ip_len - 1);
        client_ip[ip_len - 1] = '\0';
        return;
    }
    
    // Strategy 1: Try getsockname() first (works for direct connections)
    struct sockaddr_in local_addr;
    socklen_t addr_len = sizeof(local_addr);
    
    if (getsockname(sock, (struct sockaddr*)&local_addr, &addr_len) == 0) {
        char detected_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &local_addr.sin_addr, detected_ip, sizeof(detected_ip));
        
        // If not localhost, use it
        if(strcmp(detected_ip, "127.0.0.1") != 0 && strcmp(detected_ip, "::1") != 0) {
            strncpy(client_ip, detected_ip, ip_len - 1);
            client_ip[ip_len - 1] = '\0';
            return;
        }
    }
    
    // Strategy 1: Multi-interface detection using getifaddrs()
    // If getsockname() returned 127.0.0.1, try to find a better interface
    struct ifaddrs *ifaddrs_ptr, *ifa;
    if(getifaddrs(&ifaddrs_ptr) == 0) {
        // Get the Name Server IP to find matching interface
        struct sockaddr_in nm_addr;
        socklen_t nm_addr_len = sizeof(nm_addr);
        if(getpeername(sock, (struct sockaddr*)&nm_addr, &nm_addr_len) == 0) {
            char nm_ip[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &nm_addr.sin_addr, nm_ip, sizeof(nm_ip));
            
            // Find interface on same network as Name Server
            for(ifa = ifaddrs_ptr; ifa != NULL; ifa = ifa->ifa_next) {
                if(ifa->ifa_addr == NULL) continue;
                if(ifa->ifa_addr->sa_family != AF_INET) continue;
                
                struct sockaddr_in *sin = (struct sockaddr_in*)ifa->ifa_addr;
                char if_ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &sin->sin_addr, if_ip, sizeof(if_ip));
                
                // Skip loopback and link-local addresses
                if(strcmp(if_ip, "127.0.0.1") == 0 || strncmp(if_ip, "169.254.", 8) == 0) {
                    continue;
                }
                
                // Use first non-loopback IPv4 address found
                strncpy(client_ip, if_ip, ip_len - 1);
                client_ip[ip_len - 1] = '\0';
                freeifaddrs(ifaddrs_ptr);
                return;
            }
        }
        freeifaddrs(ifaddrs_ptr);
    }
    
    // Fallback to 127.0.0.1 (maintains backwards compatibility)
    strncpy(client_ip, "127.0.0.1", ip_len - 1);
    client_ip[ip_len - 1] = '\0';
}

// Receive a complete Message structure - handles partial receives over network
// Returns number of bytes received, or -1 on error, 0 on connection closed
int recv_complete_message(int sock, Message *msg) {
    // Initialize message to avoid garbage values
    memset(msg, 0, sizeof(Message));
    
    size_t total_received = 0;
    char *buffer = (char*)msg;
    
    while(total_received < sizeof(Message)) {
        int bytes = recv(sock, buffer + total_received, sizeof(Message) - total_received, 0);
        
        if(bytes <= 0) {
            // Connection closed or error
            if(bytes == 0) {
                return 0; // Connection closed gracefully
            }
            return -1; // Error occurred
        }
        
        total_received += bytes;
    }
    
    return total_received;
}

// Send a complete Message structure - handles partial sends over network
// Returns number of bytes sent, or -1 on error
int send_complete_message(int sock, const Message *msg) {
    size_t total_sent = 0;
    const char *buffer = (const char*)msg;
    
    while(total_sent < sizeof(Message)) {
        int bytes = send(sock, buffer + total_sent, sizeof(Message) - total_sent, 0);
        
        if(bytes < 0) {
            // Error occurred
            if(errno == EAGAIN || errno == EWOULDBLOCK) {
                // Would block - this shouldn't happen with blocking socket, but handle it
                continue;
            }
            return -1; // Error occurred
        }
        
        total_sent += bytes;
    }
    
    return total_sent;
}

void init_client() {
    printf("Enter your username: ");
    fgets(client.username, MAX_USERNAME, stdin);
    client.username[strcspn(client.username, "\n")] = 0;

    // Validate username
    if(!validate_username(client.username)) {
        printf("Invalid username. Exiting.\n");
        exit(1);
    }

    // Check for environment variable first, then default
    char *nm_ip_env = getenv("NM_IP");
    if(nm_ip_env) {
        strcpy(client.nm_ip, nm_ip_env);
    } else {
        strcpy(client.nm_ip, NM_IP);
    }

    // Check for NM_PORT environment variable, otherwise use default from common.h
    char *nm_port_env = getenv("NM_PORT");
    if(nm_port_env) {
        client.nm_port = atoi(nm_port_env);
        if(client.nm_port <= 0 || client.nm_port > 65535) {
            printf("Invalid NM_PORT environment variable: %s. Using default %d\n", nm_port_env, NM_PORT);
            client.nm_port = NM_PORT;
        }
    } else {
        client.nm_port = NM_PORT;
    }
    client.session_active = 1;
    update_activity();

    printf("Connecting to Name Server at %s:%d...\n", client.nm_ip, client.nm_port);

    // Register with NM
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        printf("❌ Failed to create socket: %s\n", strerror(errno));
        exit(1);
    }
    
    struct sockaddr_in nm_addr;
    nm_addr.sin_family = AF_INET;
    nm_addr.sin_port = htons(client.nm_port);
    
    if (inet_pton(AF_INET, client.nm_ip, &nm_addr.sin_addr) <= 0) {
        printf("❌ Invalid Name Server IP address: %s\n", client.nm_ip);
        close(sock);
        exit(1);
    }

    // Set connection timeout (increased for network connections)
    struct timeval timeout;
    timeout.tv_sec = 10;  // Increased from 5 to 10 seconds
    timeout.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    if(connect(sock, (struct sockaddr*)&nm_addr, sizeof(nm_addr)) < 0) {
        printf("❌ Failed to connect to Name Server at %s:%d\n", client.nm_ip, client.nm_port);
        printf("   Error: %s\n", strerror(errno));
        printf("   Possible causes:\n");
        printf("   - Name Server is not running\n");
        printf("   - Firewall is blocking port %d\n", client.nm_port);
        printf("   - Wrong IP address (check with: ifconfig)\n");
        printf("   - Network connectivity issue\n");
        close(sock);
        exit(1);
    }

    // Get the actual client IP address from the connected socket
    char client_ip[INET_ADDRSTRLEN];
    get_client_ip_from_socket(sock, client_ip, sizeof(client_ip));
    
    Message msg;
    msg.operation = OP_REGISTER_CLIENT;
    strcpy(msg.username, client.username);
    // Port 9999 is a placeholder - clients don't listen for connections
    // The actual connection port is detected by the server via getpeername()
    sprintf(msg.data, "%s 9999", client_ip);  // Use actual client IP instead of 127.0.0.1

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to register with Name Server: %s\n", strerror(errno));
        close(sock);
        exit(1);
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    if(bytes <= 0) {
        printf("❌ No response from Name Server: %s\n", bytes == 0 ? "Connection closed" : strerror(errno));
        close(sock);
        exit(1);
    }

    close(sock);

    printf("✓ Connected to Name Server as %s\n", client.username);
    update_activity();
}

int connect_to_nm() {
    // Check session timeout
    check_session_timeout();
    if(!client.session_active) {
        return -1;
    }

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in nm_addr;
    nm_addr.sin_family = AF_INET;
    nm_addr.sin_port = htons(client.nm_port);
    inet_pton(AF_INET, client.nm_ip, &nm_addr.sin_addr);

    // Set timeout (increased for network connections)
    struct timeval timeout;
    timeout.tv_sec = 10;
    timeout.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    if(connect(sock, (struct sockaddr*)&nm_addr, sizeof(nm_addr)) < 0) {
        close(sock);
        return -1;
    }
    update_activity();
    return sock;
}

void cmd_view(char *args) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_VIEW;
    strcpy(msg.username, client.username);
    msg.flags = 0;

    // Parse flags - handle both separate (-a -l) and combined (-al) formats
    // Check for -a flag (can be standalone or part of -al)
    if(strstr(args, "-a")) msg.flags |= 1;
    // Check for -l flag (can be standalone, part of -al, or part of -la)
    if(strstr(args, "-l") || strstr(args, "-al") || strstr(args, "-la")) msg.flags |= 2;

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_create(char *filename) {
    // Validate filename
    if(!validate_filename(filename)) {
        return;
    }

    printf("Creating file '%s'...\n", filename);

    int sock = connect_to_nm();
    if(sock < 0) {
        printf("❌ Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    memset(&msg, 0, sizeof(Message)); // Initialize message
    msg.operation = OP_CREATE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    // Check for success: OP_ACK indicates success, or error_code == ERR_SUCCESS
    if(response.operation == OP_ACK || response.error_code == ERR_SUCCESS) {
        printf("✓ %s\n", response.data);
    } else {
        // Show server's error message if available, otherwise use error code string
        if(response.data[0] != '\0') {
            printf("❌ Error: %s\n", response.data);
        } else {
            printf("❌ Error: %s\n", get_error_string(response.error_code));
        }
    }

    close(sock);
    update_activity();
}

void cmd_read(char *filename) {
    // Validate filename
    if(!validate_filename(filename)) {
        return;
    }

    printf("Reading file '%s'...\n", filename);

    int sock = connect_to_nm();
    if(sock < 0) {
        printf("❌ Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    memset(&msg, 0, sizeof(Message)); // Clear message structure
    msg.operation = OP_READ;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);

    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code != ERR_SUCCESS) {
        printf("❌ Error: %s\n", get_error_string(response.error_code));
        close(sock);
        return;
    }

    // Parse SS info (may include folder path)
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    char folder_path[MAX_PATH_LENGTH] = "";
    if(sscanf(response.data, "%s %d %s", ss_ip, &ss_port, folder_path) < 2) {
        if(sscanf(response.data, "%s %d", ss_ip, &ss_port) < 2) {
            printf("❌ Error: Invalid response from Name Server\n");
            close(sock);
            return;
        }
    }
    close(sock);

    printf("Connecting to Storage Server...\n");

    // Connect to SS
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    // Set timeout for Storage Server connection
    struct timeval timeout;
    timeout.tv_sec = 10;
    timeout.tv_usec = 0;
    setsockopt(ss_sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(ss_sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss_port);
    inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) < 0) {
        printf("❌ Failed to connect to Storage Server\n");
        return;
    }

    // Extract actual filename (remove folder path if present)
    char actual_filename[MAX_FILENAME];
    char *slash_pos = strrchr(filename, '/');
    if(slash_pos) {
        strcpy(actual_filename, slash_pos + 1);
    } else {
        strcpy(actual_filename, filename);
    }

    // Clear and include folder path in message to SS if present
    memset(msg.data, 0, MAX_BUFFER_SIZE);
    strcpy(msg.filename, actual_filename); // Send actual filename to SS
    if(folder_path[0] != '\0') {
        strcpy(msg.data, folder_path);
    }
    if(send_complete_message(ss_sock, &msg) < 0) {
        printf("❌ Failed to send request to Storage Server: %s\n", strerror(errno));
        close(ss_sock);
        return;
    }
    
    int ss_bytes = recv_complete_message(ss_sock, &response);

    if(ss_bytes <= 0) {
        printf("❌ Error: Connection lost or timeout\n");
        close(ss_sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("❌ Error: %s\n", get_error_string(response.error_code));
    }

    close(ss_sock);
    update_activity();
}

void cmd_write(char *filename, int sentence_num) {
    // Validate filename
    if(!validate_filename(filename)) {
        return;
    }

    // Validate sentence number
    if(sentence_num < 0 || sentence_num >= MAX_FILES) {
        printf("❌ Error: Invalid sentence number (0-%d)\n", MAX_FILES - 1);
        return;
    }

    printf("Requesting write access for '%s' sentence %d...\n", filename, sentence_num);

    int sock = connect_to_nm();
    if(sock < 0) {
        printf("❌ Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_WRITE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    msg.sentence_num = sentence_num;

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);

    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code != ERR_SUCCESS) {
        printf("❌ Error: %s\n", get_error_string(response.error_code));
        close(sock);
        return;
    }

    // Parse SS info (may include folder path)
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    char folder_path[MAX_PATH_LENGTH] = "";
    if(sscanf(response.data, "%s %d %s", ss_ip, &ss_port, folder_path) < 2) {
        sscanf(response.data, "%s %d", ss_ip, &ss_port); // Backward compatible
    }

    printf("Connecting to Storage Server at %s:%d...\n", ss_ip, ss_port);

    // Connect to SS
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    if(ss_sock < 0) {
        printf("❌ Failed to create socket: %s\n", strerror(errno));
        close(sock);
        return;
    }
    
    // Set timeout for Storage Server connection
    struct timeval timeout;
    timeout.tv_sec = 10;
    timeout.tv_usec = 0;
    setsockopt(ss_sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(ss_sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss_port);
    
    if(inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr) <= 0) {
        printf("❌ Invalid Storage Server IP address: %s\n", ss_ip);
        close(ss_sock);
        close(sock);
        return;
    }

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) < 0) {
        printf("❌ Failed to connect to Storage Server at %s:%d\n", ss_ip, ss_port);
        printf("   Error: %s\n", strerror(errno));
        printf("   Possible causes:\n");
        printf("   - Storage Server is not running\n");
        printf("   - Firewall is blocking port %d\n", ss_port);
        printf("   - Network connectivity issue\n");
        close(ss_sock);
        close(sock);
        return;
    }

    // Extract actual filename (remove folder path if present)
    char actual_filename[MAX_FILENAME];
    char *slash_pos = strrchr(filename, '/');
    if(slash_pos) {
        strcpy(actual_filename, slash_pos + 1);
    } else {
        strcpy(actual_filename, filename);
    }

    // Clear and include folder path in message to SS if present
    memset(msg.data, 0, MAX_BUFFER_SIZE);
    strcpy(msg.filename, actual_filename); // Send actual filename to SS
    if(folder_path[0] != '\0') {
        strcpy(msg.data, folder_path);
    }
    if(send_complete_message(ss_sock, &msg) < 0) {
        printf("❌ Failed to send request to Storage Server: %s\n", strerror(errno));
        close(ss_sock);
        close(sock);
        return;
    }
    
    bytes = recv_complete_message(ss_sock, &response);

    if(bytes <= 0 || response.error_code != ERR_SUCCESS) {
        if(bytes > 0 && response.data[0] != '\0') {
            printf("❌ Error: %s\n", response.data);
        } else {
            printf("❌ Error: %s\n", bytes <= 0 ? "Connection lost" : get_error_string(response.error_code));
        }
        close(ss_sock);
        close(sock);
        return;
    }

    printf("✓ Write session started\n");

    // Read word updates from user
    printf("Enter words (format: <index> <word>). Type ETIRW when finished.\n");
    printf("Note: Use delimiters (. ! ?) to create new sentences.\n");
    printf("      Indices can be non-sequential (e.g., 0, 3, 5, 2).\n");
    char line[MAX_BUFFER_SIZE];

    while(1) {
        printf("Client: ");
        if(!fgets(line, sizeof(line), stdin)) break;
        line[strcspn(line, "\n")] = 0;

        // Check for ETIRW command to end write session
        if(strcasecmp(line, "ETIRW") == 0) {
            Message end_msg;
            memset(&end_msg, 0, sizeof(Message));  // Clear the message structure
            strcpy(end_msg.data, "ETIRW");
            if(send_complete_message(ss_sock, &end_msg) < 0) {
                printf("❌ Failed to send ETIRW: %s\n", strerror(errno));
            }
            break;
        }

        // Parse input - support content with spaces
        int word_idx;
        char *space_pos = strchr(line, ' ');
        if(space_pos && sscanf(line, "%d", &word_idx) == 1) {
            // Extract content (everything after first space)
            char *content_start = space_pos + 1;

            // Validate content length
            if(strlen(content_start) >= MAX_WORD_LENGTH) {
                printf("⚠️  Warning: Content too long (max %d characters)\n", MAX_WORD_LENGTH - 1);
                continue;
            }

            // Validate index (non-negative, reasonable bounds)
            if(word_idx < 0) {
                printf("⚠️  Warning: Word index cannot be negative (got %d)\n", word_idx);
                continue;
            }

            if(word_idx >= 200) {
                printf("⚠️  Warning: Word index out of range (max 199, got %d)\n", word_idx);
                continue;
            }

            Message update;
            memset(&update, 0, sizeof(Message));  // Clear the message structure
            strcpy(update.data, line); // Send full line including spaces

            if(send_complete_message(ss_sock, &update) < 0) {
                printf("❌ Connection lost\n");
                break;
            }

            bytes = recv_complete_message(ss_sock, &response);
            if(bytes <= 0) {
                printf("❌ Connection lost\n");
                break;
            }

            if(response.error_code != ERR_SUCCESS) {
                printf("❌ Error: %s\n", response.data);
            } else {
                // Check if delimiter was detected - only print informational messages
                if(strstr(response.data, "Delimiter detected")) {
                    printf("ℹ️  %s\n", response.data);
                }
                // Don't print "ACK" for every word - less verbose
            }
        } else {
            printf("⚠️  Invalid format. Use: <index> <content>\n");
            printf("   Or type ETIRW to finish writing.\n");
        }

        update_activity();
    }

    printf("Processing write...\n");

    // Receive final response with timeout to avoid hanging
    struct timeval tv;
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    setsockopt(ss_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    bytes = recv_complete_message(ss_sock, &response);

    if(bytes > 0) {
        if(response.error_code == ERR_SUCCESS) {
            printf("✓ %s\n", response.data);
        } else {
            printf("❌ Error: %s\n", response.data);
        }
    } else if(bytes == 0) {
        printf("⚠️  Connection closed by server\n");
    } else {
        printf("❌ Connection lost or timeout during final confirmation\n");
    }

    close(ss_sock);
    close(sock);
    update_activity();
}

void cmd_delete(char *filename) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_DELETE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_info(char *filename) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_INFO;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_stream(char *filename) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_STREAM;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code != ERR_SUCCESS) {
        printf("Error: %s\n", get_error_string(response.error_code));
        close(sock);
        return;
    }

    // Parse SS info (may include folder path)
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    char folder_path[MAX_PATH_LENGTH] = "";
    if(sscanf(response.data, "%s %d %s", ss_ip, &ss_port, folder_path) < 2) {
        sscanf(response.data, "%s %d", ss_ip, &ss_port); // Backward compatible
    }
    close(sock);

    // Connect to SS
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    // Set timeout for Storage Server connection
    struct timeval timeout;
    timeout.tv_sec = 10;
    timeout.tv_usec = 0;
    setsockopt(ss_sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(ss_sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss_port);
    inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) < 0) {
        printf("Failed to connect to Storage Server\n");
        return;
    }

    // Include folder path in message to SS if present
    if(folder_path[0] != '\0') {
        strcpy(msg.data, folder_path);
    }
    send_complete_message(ss_sock, &msg);

    // Receive and display words one by one
    while(1) {
        int bytes = recv_complete_message(ss_sock, &response);

        if(bytes <= 0) {
            printf("\n❌ Error: Storage server disconnected during streaming\n");
            break;
        }

        if(response.error_code != ERR_SUCCESS) {
            printf("\nError: %s\n", get_error_string(response.error_code));
            break;
        }

        if(strcmp(response.data, "STREAM_END") == 0) {
            printf("\n");
            break;
        }

        printf("%s ", response.data);
        fflush(stdout);
    }

    close(ss_sock);
}

void cmd_list_users() {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_LIST_USERS;
    strcpy(msg.username, client.username);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_add_access(char *flag, char *filename, char *username) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_ADD_ACCESS;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    int permission = (strcmp(flag, "-W") == 0) ? ACCESS_WRITE : ACCESS_READ;
    sprintf(msg.data, "%s %d", username, permission);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_rem_access(char *filename, char *username) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_REM_ACCESS;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, username);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_exec(char *filename) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_EXEC;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    msg.data[0] = '\0'; // Empty - NM will fetch from SS directly

    printf("Executing file '%s'...\n", filename);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send EXEC request\n");
        close(sock);
        return;
    }

    Message response;
    int output_received = 0;
    int error_occurred = 0;

    // Receive streaming output - server sends multiple messages
    // Each line of output comes as a separate message with error_code = ERR_SUCCESS
    // Final message indicates completion (may have EXEC_COMPLETE prefix or different error_code)
    while(1) {
        // Receive complete message - TCP may deliver partial messages, so we need to loop
        size_t total_received = 0;
        char *buffer = (char*)&response;

        while(total_received < sizeof(Message)) {
            int bytes = recv(sock, buffer + total_received, sizeof(Message) - total_received, 0);

            if(bytes <= 0) {
                if(bytes == 0) {
                    // Connection closed by server
                    if(!output_received && !error_occurred) {
                        printf("❌ Connection closed by server during execution\n");
                    }
                } else {
                    // recv() error
                    if(!output_received && !error_occurred) {
                        printf("❌ Connection lost during execution: %s\n", strerror(errno));
                    }
                }
                goto exit_loop;
            }

            total_received += bytes;
        }

        // Check if this is an error message
        if(response.operation == OP_ERROR ||
           (response.error_code != ERR_SUCCESS && strncmp(response.data, "EXEC_COMPLETE:", 14) != 0)) {
            printf("❌ Error: %s\n", response.data[0] ? response.data : get_error_string(response.error_code));
            error_occurred = 1;
            break;
        }

        // Check if this is the completion message
        if(strncmp(response.data, "EXEC_COMPLETE:", 14) == 0) {
            // Execution completed - check if command failed
            if(response.error_code != ERR_SUCCESS) {
                // Command executed but returned non-zero exit status
                // Extract status from message if needed, but don't print completion message
                // (output was already displayed)
            }
            break;
        }

        // This is an output line - display it
        printf("%s", response.data);
        fflush(stdout);
        output_received = 1;
    }

exit_loop:
    close(sock);
    update_activity();
}

void cmd_undo(char *filename) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_UNDO;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code != ERR_SUCCESS) {
        printf("Error: %s\n", get_error_string(response.error_code));
        close(sock);
        return;
    }

    // Parse SS info (may include folder path)
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    char folder_path[MAX_PATH_LENGTH] = "";
    if(sscanf(response.data, "%s %d %s", ss_ip, &ss_port, folder_path) < 2) {
        sscanf(response.data, "%s %d", ss_ip, &ss_port); // Backward compatible
    }
    close(sock);

    // Connect to SS
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss_port);
    inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        // Clear and include folder path in message to SS if present
        memset(msg.data, 0, MAX_BUFFER_SIZE);
        if(folder_path[0] != '\0') {
            strcpy(msg.data, folder_path);
        }
        if(send_complete_message(ss_sock, &msg) < 0) {
            printf("❌ Failed to send request: %s\n", strerror(errno));
            close(ss_sock);
            return;
        }
        int bytes = recv_complete_message(ss_sock, &response);
        if(bytes > 0) {
            printf("%s\n", response.data);
        } else {
            printf("❌ Connection lost\n");
            close(ss_sock);
            return;
        }
    } else {
        printf("❌ Failed to connect to Storage Server\n");
    }

    close(ss_sock);
}

void cmd_request_access(char *flag, char *filename) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_REQUEST_ACCESS;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, flag); // Store flag (-R or -W)

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", response.data[0] ? response.data : get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_list_requests() {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_LIST_REQUESTS;
    strcpy(msg.username, client.username);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_approve_request(char *filename, char *requester) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_APPROVE_REQUEST;
    strcpy(msg.username, client.username);
    sprintf(msg.data, "%s %s", filename, requester);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", response.data[0] ? response.data : get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_reject_request(char *filename, char *requester) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_REJECT_REQUEST;
    strcpy(msg.username, client.username);
    sprintf(msg.data, "%s %s", filename, requester);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", response.data[0] ? response.data : get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_checkpoint(char *filename, char *tag) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_CHECKPOINT;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, tag);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", response.data[0] ? response.data : get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_view_checkpoint(char *filename, char *tag) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_VIEWCHECKPOINT;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, tag);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", response.data[0] ? response.data : get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_revert(char *filename, char *tag) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_REVERT;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, tag);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", response.data[0] ? response.data : get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_list_checkpoints(char *filename) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_LISTCHECKPOINTS;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_create_folder(char *foldername) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_CREATEFOLDER;
    strcpy(msg.username, client.username);
    strcpy(msg.data, foldername);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", response.data[0] ? response.data : get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_move(char *filename, char *foldername) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_MOVE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);
    strcpy(msg.data, foldername);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s\n", response.data);
    } else {
        printf("Error: %s\n", response.data[0] ? response.data : get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_view_folder(char *foldername) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_VIEWFOLDER;
    strcpy(msg.username, client.username);
    strcpy(msg.data, foldername);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void cmd_get_editors(char *filename) {
    int sock = connect_to_nm();
    if(sock < 0) {
        printf("Failed to connect to Name Server\n");
        return;
    }

    Message msg;
    msg.operation = OP_GET_EDITORS;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    if(send_complete_message(sock, &msg) < 0) {
        printf("❌ Failed to send request: %s\n", strerror(errno));
        close(sock);
        return;
    }

    Message response;
    int bytes = recv_complete_message(sock, &response);
    
    if(bytes <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
        printf("%s", response.data);
    } else {
        printf("Error: %s\n", get_error_string(response.error_code));
    }

    close(sock);
}

void print_help() {
    printf("\n📋 Available Commands:\n");
    printf("  VIEW [-a] [-l]              - List files\n");
    printf("  CREATE <filename>           - Create a new file\n");
    printf("  READ <filename>             - Read file content\n");
    printf("  WRITE <filename> <sent_num> - Write to a file (use ETIRW to finish)\n");
    printf("  DELETE <filename>           - Delete a file\n");
    printf("  INFO <filename>             - Get file information\n");
    printf("  STREAM <filename>           - Stream file content\n");
    printf("  UNDO <filename>             - Undo last change\n");
    printf("  LIST                        - List all users\n");
    printf("  ADDACCESS -R/-W <file> <user> - Add access\n");
    printf("  REMACCESS <file> <user>     - Remove access\n");
    printf("  REQUESTACCESS -R/-W <file>  - Request access to file\n");
    printf("  LISTREQUESTS                 - List pending access requests\n");
    printf("  APPROVEREQUEST <file> <user> - Approve access request\n");
    printf("  REJECTREQUEST <file> <user> - Reject access request\n");
    printf("  CHECKPOINT <file> <tag>     - Create checkpoint\n");
    printf("  VIEWCHECKPOINT <file> <tag>  - View checkpoint content\n");
    printf("  REVERT <file> <tag>         - Revert to checkpoint\n");
    printf("  LISTCHECKPOINTS <file>      - List all checkpoints\n");
    printf("  CREATEFOLDER <foldername>    - Create a folder\n");
    printf("  MOVE <filename> <folder>    - Move file to folder\n");
    printf("  VIEWFOLDER <foldername>     - List files in folder\n");
    printf("  GETEDITORS <filename>       - Show who is editing which sentences\n");
    printf("  EXEC <filename>             - Execute file as commands\n");
    printf("  HELP                        - Show this help\n");
    printf("  EXIT                        - Exit the client\n\n");
    printf("📝 Write Session Tips:\n");
    printf("  - Word indices can be non-sequential (e.g., 0, 3, 5, 2)\n");
    printf("  - Use ETIRW to end the write session and save\n");
    printf("  - Sentence delimiters (. ! ?) create new sentences automatically\n\n");
}

int main(int argc, char *argv[]) {
    printf("╔════════════════════════════════════════╗\n");
    printf("║   Network File System - Client v1.0   ║\n");
    printf("╚════════════════════════════════════════╝\n\n");

    // Allow specifying NM IP as command-line argument
    if(argc > 1) {
        printf("Using Name Server IP: %s\n", argv[1]);
    }

    init_client();

    char command[MAX_BUFFER_SIZE];
    char cmd[64], arg1[256], arg2[256], arg3[256];

    print_help();

    while(1) {
        check_session_timeout();
        if(!client.session_active) {
            printf("\n⚠️  Session expired. Please restart the client.\n");
            break;
        }

        printf("Client> ");
        if(!fgets(command, sizeof(command), stdin)) break;

        command[strcspn(command, "\n")] = 0;
        if(strlen(command) == 0) continue;

        memset(arg1, 0, sizeof(arg1));
        memset(arg2, 0, sizeof(arg2));
        memset(arg3, 0, sizeof(arg3));
        int args = sscanf(command, "%s %s %s %s", cmd, arg1, arg2, arg3);

        if(strcasecmp(cmd, "EXIT") == 0 || strcasecmp(cmd, "QUIT") == 0) {
            printf("👋 Goodbye!\n");
            break;
        } else if(strcasecmp(cmd, "HELP") == 0) {
            print_help();
        } else if(strcasecmp(cmd, "VIEW") == 0) {
            cmd_view(args > 1 ? arg1 : "");
        } else if(strcasecmp(cmd, "CREATE") == 0) {
            if(args < 2) {
                printf("Usage: CREATE <filename>\n");
            } else {
                cmd_create(arg1);
            }
        } else if(strcasecmp(cmd, "READ") == 0) {
            if(args < 2) {
                printf("Usage: READ <filename>\n");
            } else {
                cmd_read(arg1);
            }
        } else if(strcasecmp(cmd, "WRITE") == 0) {
            if(args < 3) {
                printf("Usage: WRITE <filename> <sentence_number>\n");
            } else {
                cmd_write(arg1, atoi(arg2));
            }
        } else if(strcasecmp(cmd, "DELETE") == 0) {
            if(args < 2) {
                printf("Usage: DELETE <filename>\n");
            } else {
                cmd_delete(arg1);
            }
        } else if(strcasecmp(cmd, "INFO") == 0) {
            if(args < 2) {
                printf("Usage: INFO <filename>\n");
            } else {
                cmd_info(arg1);
            }
        } else if(strcasecmp(cmd, "STREAM") == 0) {
            if(args < 2) {
                printf("Usage: STREAM <filename>\n");
            } else {
                cmd_stream(arg1);
            }
        } else if(strcasecmp(cmd, "UNDO") == 0) {
            if(args < 2) {
                printf("Usage: UNDO <filename>\n");
            } else {
                cmd_undo(arg1);
            }
        } else if(strcasecmp(cmd, "LIST") == 0) {
            cmd_list_users();
        } else if(strcasecmp(cmd, "ADDACCESS") == 0) {
            if(args < 4) {
                printf("Usage: ADDACCESS -R/-W <filename> <username>\n");
            } else {
                if(!validate_username(arg3)) {
                    continue;
                }
                cmd_add_access(arg1, arg2, arg3);
            }
        } else if(strcasecmp(cmd, "REMACCESS") == 0) {
            if(args < 3) {
                printf("Usage: REMACCESS <filename> <username>\n");
            } else {
                if(!validate_username(arg2)) {
                    continue;
                }
                cmd_rem_access(arg1, arg2);
            }
        } else if(strcasecmp(cmd, "EXEC") == 0) {
            if(args < 2) {
                printf("Usage: EXEC <filename>\n");
            } else {
                cmd_exec(arg1);
            }
        } else if(strcasecmp(cmd, "REQUESTACCESS") == 0) {
            if(args < 3) {
                printf("Usage: REQUESTACCESS -R/-W <filename>\n");
            } else {
                cmd_request_access(arg1, arg2);
            }
        } else if(strcasecmp(cmd, "LISTREQUESTS") == 0) {
            cmd_list_requests();
        } else if(strcasecmp(cmd, "APPROVEREQUEST") == 0) {
            if(args < 3) {
                printf("Usage: APPROVEREQUEST <filename> <requester>\n");
            } else {
                if(!validate_username(arg2)) {
                    continue;
                }
                cmd_approve_request(arg1, arg2);
            }
        } else if(strcasecmp(cmd, "REJECTREQUEST") == 0) {
            if(args < 3) {
                printf("Usage: REJECTREQUEST <filename> <requester>\n");
            } else {
                if(!validate_username(arg2)) {
                    continue;
                }
                cmd_reject_request(arg1, arg2);
            }
        } else if(strcasecmp(cmd, "CHECKPOINT") == 0) {
            if(args < 3) {
                printf("Usage: CHECKPOINT <filename> <checkpoint_tag>\n");
            } else {
                cmd_checkpoint(arg1, arg2);
            }
        } else if(strcasecmp(cmd, "VIEWCHECKPOINT") == 0) {
            if(args < 3) {
                printf("Usage: VIEWCHECKPOINT <filename> <checkpoint_tag>\n");
            } else {
                cmd_view_checkpoint(arg1, arg2);
            }
        } else if(strcasecmp(cmd, "REVERT") == 0) {
            if(args < 3) {
                printf("Usage: REVERT <filename> <checkpoint_tag>\n");
            } else {
                cmd_revert(arg1, arg2);
            }
        } else if(strcasecmp(cmd, "LISTCHECKPOINTS") == 0) {
            if(args < 2) {
                printf("Usage: LISTCHECKPOINTS <filename>\n");
            } else {
                cmd_list_checkpoints(arg1);
            }
        } else if(strcasecmp(cmd, "CREATEFOLDER") == 0) {
            if(args < 2) {
                printf("Usage: CREATEFOLDER <foldername>\n");
            } else {
                cmd_create_folder(arg1);
            }
        } else if(strcasecmp(cmd, "MOVE") == 0) {
            if(args < 3) {
                printf("Usage: MOVE <filename> <foldername>\n");
            } else {
                cmd_move(arg1, arg2);
            }
        } else if(strcasecmp(cmd, "VIEWFOLDER") == 0) {
            if(args < 2) {
                printf("Usage: VIEWFOLDER <foldername>\n");
            } else {
                cmd_view_folder(arg1);
            }
        } else if(strcasecmp(cmd, "GETEDITORS") == 0) {
            if(args < 2) {
                printf("Usage: GETEDITORS <filename>\n");
            } else {
                cmd_get_editors(arg1);
            }
        } else {
            printf("❌ Unknown command. Type HELP for available commands.\n");
        }

        update_activity();
    }

    return 0;
}