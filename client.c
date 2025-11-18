#include "common.h"
#include <signal.h>
#include <sys/time.h>
#include <ctype.h>

#define NM_IP "127.0.0.1"
#define NM_PORT 8080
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

    // Check for invalid characters
    const char *invalid_chars = "/\\:*?\"<>|";
    for(int i = 0; filename[i] != '\0'; i++) {
        if(strchr(invalid_chars, filename[i])) {
            printf("Error: Filename contains invalid character: '%c'\n", filename[i]);
            return 0;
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

void init_client() {
    printf("Enter your username: ");
    fgets(client.username, MAX_USERNAME, stdin);
    client.username[strcspn(client.username, "\n")] = 0;

    // Validate username
    if(!validate_username(client.username)) {
        printf("Invalid username. Exiting.\n");
        exit(1);
    }

    strcpy(client.nm_ip, NM_IP);
    client.nm_port = NM_PORT;
    client.session_active = 1;
    update_activity();

    printf("Connecting to Name Server...\n");

    // Register with NM
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in nm_addr;
    nm_addr.sin_family = AF_INET;
    nm_addr.sin_port = htons(client.nm_port);
    inet_pton(AF_INET, client.nm_ip, &nm_addr.sin_addr);

    // Set connection timeout
    struct timeval timeout;
    timeout.tv_sec = 5;
    timeout.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    if(connect(sock, (struct sockaddr*)&nm_addr, sizeof(nm_addr)) < 0) {
        printf("❌ Failed to connect to Name Server\n");
        exit(1);
    }

    Message msg;
    msg.operation = OP_REGISTER_CLIENT;
    strcpy(msg.username, client.username);
    sprintf(msg.data, "127.0.0.1 9999");

    if(send(sock, &msg, sizeof(Message), 0) < 0) {
        printf("❌ Failed to register with Name Server\n");
        close(sock);
        exit(1);
    }

    Message response;
    if(recv(sock, &response, sizeof(Message), 0) <= 0) {
        printf("❌ No response from Name Server\n");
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

    // Set timeout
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

    // Parse flags
    if(strstr(args, "-a")) msg.flags |= 1;
    if(strstr(args, "-l")) msg.flags |= 2;

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    recv(sock, &response, sizeof(Message), 0);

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
    msg.operation = OP_CREATE;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    if(send(sock, &msg, sizeof(Message), 0) < 0) {
        printf("❌ Failed to send request\n");
        close(sock);
        return;
    }

    Message response;
    if(recv(sock, &response, sizeof(Message), 0) <= 0) {
        printf("❌ Connection lost or timeout\n");
        close(sock);
        return;
    }

    if(response.error_code == ERR_SUCCESS) {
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
    msg.operation = OP_READ;
    strcpy(msg.username, client.username);
    strcpy(msg.filename, filename);

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    int bytes = recv(sock, &response, sizeof(Message), 0);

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

    // Parse SS info
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    sscanf(response.data, "%s %d", ss_ip, &ss_port);
    close(sock);

    printf("Connecting to Storage Server...\n");

    // Connect to SS
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss_port);
    inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) < 0) {
        printf("❌ Failed to connect to Storage Server\n");
        return;
    }

    send(ss_sock, &msg, sizeof(Message), 0);
    recv(ss_sock, &response, sizeof(Message), 0);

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

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    int bytes = recv(sock, &response, sizeof(Message), 0);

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

    // Parse SS info
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    sscanf(response.data, "%s %d", ss_ip, &ss_port);

    printf("Connecting to Storage Server...\n");

    // Connect to SS
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss_port);
    inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) < 0) {
        printf("❌ Failed to connect to Storage Server\n");
        close(sock);
        return;
    }

    send(ss_sock, &msg, sizeof(Message), 0);
    bytes = recv(ss_sock, &response, sizeof(Message), 0);

    if(bytes <= 0 || response.error_code != ERR_SUCCESS) {
        printf("❌ Error: %s\n", bytes <= 0 ? "Connection lost" : get_error_string(response.error_code));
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
            strcpy(end_msg.data, "ETIRW");
            send(ss_sock, &end_msg, sizeof(Message), 0);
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
            strcpy(update.data, line); // Send full line including spaces

            if(send(ss_sock, &update, sizeof(Message), 0) < 0) {
                printf("❌ Connection lost\n");
                break;
            }

            bytes = recv(ss_sock, &response, sizeof(Message), 0);
            if(bytes <= 0) {
                printf("❌ Connection lost\n");
                break;
            }

            if(response.error_code != ERR_SUCCESS) {
                printf("❌ Error: %s\n", get_error_string(response.error_code));
            } else {
                // Check if delimiter was detected
                if(strstr(response.data, "Delimiter detected")) {
                    printf("ℹ️  %s\n", response.data);
                }
            }
        } else {
            printf("⚠️  Invalid format. Use: <index> <content>\n");
            printf("   Or type ETIRW to finish writing.\n");
        }

        update_activity();
    }

    printf("Processing write...\n");
    bytes = recv(ss_sock, &response, sizeof(Message), 0);

    if(bytes > 0) {
        printf("✓ %s\n", response.data);
    } else {
        printf("❌ Connection lost during final confirmation\n");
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

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    recv(sock, &response, sizeof(Message), 0);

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

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    recv(sock, &response, sizeof(Message), 0);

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

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    recv(sock, &response, sizeof(Message), 0);

    if(response.error_code != ERR_SUCCESS) {
        printf("Error: %s\n", get_error_string(response.error_code));
        close(sock);
        return;
    }

    // Parse SS info
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    sscanf(response.data, "%s %d", ss_ip, &ss_port);
    close(sock);

    // Connect to SS
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss_port);
    inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) < 0) {
        printf("Failed to connect to Storage Server\n");
        return;
    }

    send(ss_sock, &msg, sizeof(Message), 0);

    // Receive and display words one by one
    while(1) {
        int bytes = recv(ss_sock, &response, sizeof(Message), 0);

        if(bytes <= 0) {
            printf("\nError: Connection lost to Storage Server\n");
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

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    recv(sock, &response, sizeof(Message), 0);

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

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    recv(sock, &response, sizeof(Message), 0);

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

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    recv(sock, &response, sizeof(Message), 0);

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

    if(send(sock, &msg, sizeof(Message), 0) < 0) {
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

    send(sock, &msg, sizeof(Message), 0);

    Message response;
    recv(sock, &response, sizeof(Message), 0);

    if(response.error_code != ERR_SUCCESS) {
        printf("Error: %s\n", get_error_string(response.error_code));
        close(sock);
        return;
    }

    // Parse SS info
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    sscanf(response.data, "%s %d", ss_ip, &ss_port);
    close(sock);

    // Connect to SS
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss_port);
    inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        send(ss_sock, &msg, sizeof(Message), 0);
        recv(ss_sock, &response, sizeof(Message), 0);
        printf("%s\n", response.data);
    }

    close(ss_sock);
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
    printf("  EXEC <filename>             - Execute file as commands\n");
    printf("  HELP                        - Show this help\n");
    printf("  EXIT                        - Exit the client\n\n");
    printf("📝 Write Session Tips:\n");
    printf("  - Word indices can be non-sequential (e.g., 0, 3, 5, 2)\n");
    printf("  - Use ETIRW to end the write session and save\n");
    printf("  - Sentence delimiters (. ! ?) create new sentences automatically\n\n");
}

int main() {
    printf("╔════════════════════════════════════════╗\n");
    printf("║   Network File System - Client v1.0   ║\n");
    printf("╚════════════════════════════════════════╝\n\n");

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
        } else {
            printf("❌ Unknown command. Type HELP for available commands.\n");
        }

        update_activity();
    }

    return 0;
}