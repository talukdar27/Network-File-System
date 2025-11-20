#include "common.h"
#include <signal.h>
#ifdef __APPLE__
#include <ifaddrs.h>
#elif __linux__
#include <ifaddrs.h>
#include <netdb.h>
#endif

// NM_PORT is now defined in common.h
#define METADATA_FILE "nm_metadata.dat"
#define CLIENTS_FILE "nm_clients.dat"  // Add this
#define REQUESTS_FILE "nm_requests.dat"
#define TRIE_CHILDREN 256
#define CACHE_SIZE 100

// Trie node for efficient file search
typedef struct TrieNode {
    struct TrieNode *children[TRIE_CHILDREN];
    int file_index; // -1 if not a complete filename
} TrieNode;

// Search cache entry
typedef struct {
    char filename[MAX_FILENAME];
    int file_index;
    time_t timestamp;
} CacheEntry;

typedef struct {
    FileMetadata files[MAX_FILES];
    int file_count;
    StorageServerInfo storage_servers[MAX_STORAGE_SERVERS];
    int ss_count;
    ClientInfo clients[MAX_CLIENTS];
    int client_count;
    AccessRequest requests[MAX_REQUESTS];
    int request_count;
    FolderMetadata folders[MAX_FILES];
    int folder_count;
    TrieNode *file_trie;
    CacheEntry search_cache[CACHE_SIZE];
    int cache_count;
    pthread_mutex_t lock;
} NameServer;

NameServer nm;

// Trie operations
TrieNode* create_trie_node() {
    TrieNode *node = (TrieNode*)malloc(sizeof(TrieNode));
    node->file_index = -1;
    for(int i = 0; i < TRIE_CHILDREN; i++) {
        node->children[i] = NULL;
    }
    return node;
}

void trie_insert(TrieNode *root, const char *filename, int file_index) {
    TrieNode *curr = root;
    for(int i = 0; filename[i] != '\0'; i++) {
        int idx = (unsigned char)filename[i];
        if(!curr->children[idx]) {
            curr->children[idx] = create_trie_node();
        }
        curr = curr->children[idx];
    }
    curr->file_index = file_index;
}

// Cache operations
int cache_search(const char *filename) {
    for(int i = 0; i < nm.cache_count; i++) {
        if(strcmp(nm.search_cache[i].filename, filename) == 0) {
            // Move to front (LRU)
            CacheEntry temp = nm.search_cache[i];
            for(int j = i; j > 0; j--) {
                nm.search_cache[j] = nm.search_cache[j-1];
            }
            nm.search_cache[0] = temp;
            nm.search_cache[0].timestamp = time(NULL);
            log_message("NM", "Cache hit for file: %s", filename);
            return nm.search_cache[0].file_index;
        }
    }
    return -1;
}

void cache_insert(const char *filename, int file_index) {
    if(nm.cache_count < CACHE_SIZE) {
        // Add new entry at front
        for(int i = nm.cache_count; i > 0; i--) {
            nm.search_cache[i] = nm.search_cache[i-1];
        }
        strcpy(nm.search_cache[0].filename, filename);
        nm.search_cache[0].file_index = file_index;
        nm.search_cache[0].timestamp = time(NULL);
        nm.cache_count++;
    } else {
        // Replace LRU entry
        for(int i = CACHE_SIZE-1; i > 0; i--) {
            nm.search_cache[i] = nm.search_cache[i-1];
        }
        strcpy(nm.search_cache[0].filename, filename);
        nm.search_cache[0].file_index = file_index;
        nm.search_cache[0].timestamp = time(NULL);
    }
    log_message("NM", "Cached file: %s at index %d", filename, file_index);
}

void cache_invalidate(const char *filename) {
    for(int i = 0; i < nm.cache_count; i++) {
        if(strcmp(nm.search_cache[i].filename, filename) == 0) {
            // Shift entries
            for(int j = i; j < nm.cache_count - 1; j++) {
                nm.search_cache[j] = nm.search_cache[j+1];
            }
            nm.cache_count--;
            log_message("NM", "Invalidated cache for file: %s", filename);
            break;
        }
    }
}

int trie_search(TrieNode *root, const char *filename) {
    // First check cache
    int cached_idx = cache_search(filename);
    if(cached_idx != -1) {
        return cached_idx;
    }

    // Perform trie search
    TrieNode *curr = root;
    for(int i = 0; filename[i] != '\0'; i++) {
        int idx = (unsigned char)filename[i];
        if(!curr->children[idx]) return -1;
        curr = curr->children[idx];
    }

    // Cache the result if found
    if(curr->file_index != -1) {
        cache_insert(filename, curr->file_index);
    }

    return curr->file_index;
}

void trie_delete(TrieNode *root, const char *filename) {
    cache_invalidate(filename);

    TrieNode *curr = root;
    for(int i = 0; filename[i] != '\0'; i++) {
        int idx = (unsigned char)filename[i];
        if(!curr->children[idx]) return;
        curr = curr->children[idx];
    }
    curr->file_index = -1;
}

// Add file to SS's file list
void ss_add_file(int ss_index, const char *filename) {
    StorageServerInfo *ss = &nm.storage_servers[ss_index];
    if(ss->num_paths < MAX_FILES) {
        strcpy(ss->accessible_paths[ss->num_paths], filename);
        ss->num_paths++;
        log_message("NM", "Added file %s to SS%d file list (total: %d)",
                    filename, ss_index, ss->num_paths);
    }
}

// Remove file from SS's file list
void ss_remove_file(int ss_index, const char *filename) {
    StorageServerInfo *ss = &nm.storage_servers[ss_index];
    for(int i = 0; i < ss->num_paths; i++) {
        if(strcmp(ss->accessible_paths[i], filename) == 0) {
            // Shift remaining files
            for(int j = i; j < ss->num_paths - 1; j++) {
                strcpy(ss->accessible_paths[j], ss->accessible_paths[j+1]);
            }
            ss->num_paths--;
            log_message("NM", "Removed file %s from SS%d file list (remaining: %d)",
                        filename, ss_index, ss->num_paths);
            break;
        }
    }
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

// Validate IP address - returns 1 if valid, 0 otherwise
// Rejects 0.0.0.0, invalid formats, and optionally NM's own IP
int is_valid_ip(const char *ip, const char *nm_ip) {
    if(!ip || strlen(ip) == 0) {
        return 0;
    }
    
    // Reject 0.0.0.0 (invalid binding address)
    if(strcmp(ip, "0.0.0.0") == 0) {
        return 0;
    }
    
    // Validate IP format using inet_pton
    struct sockaddr_in sa;
    if(inet_pton(AF_INET, ip, &(sa.sin_addr)) != 1) {
        return 0;
    }
    
    // If nm_ip is provided and matches, reject (SS and NM on same device - use localhost instead)
    if(nm_ip && strlen(nm_ip) > 0 && strcmp(ip, nm_ip) == 0) {
        // Allow if both are localhost (single-device mode)
        if(strcmp(ip, "127.0.0.1") != 0 && strcmp(ip, "::1") != 0) {
            return 0;
        }
    }
    
    return 1;
}

// Set socket timeout for send and receive operations
void set_socket_timeout(int sock, int seconds) {
    struct timeval timeout;
    timeout.tv_sec = seconds;
    timeout.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
}

void init_name_server() {
    nm.file_count = 0;
    nm.ss_count = 0;
    nm.client_count = 0;
    nm.request_count = 0;
    nm.folder_count = 0;
    nm.cache_count = 0;
    nm.file_trie = create_trie_node();
    pthread_mutex_init(&nm.lock, NULL);

    // Load metadata from file if exists
    FILE *fp = fopen(METADATA_FILE, "rb");
    if(fp) {
        fread(&nm.file_count, sizeof(int), 1, fp);
        fread(nm.files, sizeof(FileMetadata), nm.file_count, fp);
        fclose(fp);

        // Initialize new fields for backward compatibility
        for(int i = 0; i < nm.file_count; i++) {
            // checkpoint_count is initialized to 0 by struct initialization
            // folder_path is initialized to empty string (root level) for old files
            if(nm.files[i].folder_path[0] == '\0') {
                // Already safe - empty string means root (backward compatible)
            }
            // replica_ss_index defaults to -1 (no replica) for backward compatibility
            if(nm.files[i].replica_ss_index == 0 && nm.ss_count <= 1) {
                nm.files[i].replica_ss_index = -1; // No replica available
            }
        }

        // Rebuild trie
        for(int i = 0; i < nm.file_count; i++) {
            trie_insert(nm.file_trie, nm.files[i].filename, i);
        }
        log_message("NM", "Loaded %d files from metadata", nm.file_count);
    }

    // Load client registry from file if exists
    fp = fopen(CLIENTS_FILE, "rb");
    if(fp) {
        fread(&nm.client_count, sizeof(int), 1, fp);
        fread(nm.clients, sizeof(ClientInfo), nm.client_count, fp);
        fclose(fp);

        // Mark all as inactive initially (they'll reconnect)
        for(int i = 0; i < nm.client_count; i++) {
            nm.clients[i].is_active = 0;
        }

        log_message("NM", "Loaded %d registered users from client registry", nm.client_count);
    }

    // Load access requests from file if exists
    fp = fopen(REQUESTS_FILE, "rb");
    if(fp) {
        fread(&nm.request_count, sizeof(int), 1, fp);
        fread(nm.requests, sizeof(AccessRequest), nm.request_count, fp);
        fclose(fp);
        log_message("NM", "Loaded %d access requests", nm.request_count);
    }
}

void save_metadata() {
    FILE *fp = fopen(METADATA_FILE, "wb");
    if(fp) {
        fwrite(&nm.file_count, sizeof(int), 1, fp);
        fwrite(nm.files, sizeof(FileMetadata), nm.file_count, fp);
        fclose(fp);
    }
}

// Add new function to save client registry
void save_clients() {
    FILE *fp = fopen(CLIENTS_FILE, "wb");
    if(fp) {
        fwrite(&nm.client_count, sizeof(int), 1, fp);
        fwrite(nm.clients, sizeof(ClientInfo), nm.client_count, fp);
        fclose(fp);
    }
}

// Save access requests to file
void save_requests() {
    FILE *fp = fopen(REQUESTS_FILE, "wb");
    if(fp) {
        fwrite(&nm.request_count, sizeof(int), 1, fp);
        fwrite(nm.requests, sizeof(AccessRequest), nm.request_count, fp);
        fclose(fp);
    }
}

int check_permission(const char *filename, const char *username, int required_perm) {
    int idx = trie_search(nm.file_trie, filename);
    if(idx == -1) return 0;

    FileMetadata *file = &nm.files[idx];

    // Owner has all permissions
    if(strcmp(file->owner, username) == 0) return 1;

    // Check access list
    for(int i = 0; i < file->access_count; i++) {
        if(strcmp(file->access_list[i].username, username) == 0) {
            if(required_perm == ACCESS_READ) {
                return file->access_list[i].permission >= ACCESS_READ;
            } else {
                return file->access_list[i].permission >= ACCESS_WRITE;
            }
        }
    }
    return 0;
}

void handle_register_ss(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    getpeername(client_sock, (struct sockaddr*)&addr, &addr_len);
    char connection_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr.sin_addr, connection_ip, sizeof(connection_ip));
    int client_port = ntohs(addr.sin_port);

    StorageServerInfo *ss = &nm.storage_servers[nm.ss_count];
    // Parse IP and ports from message (format: "IP nm_port client_port")
    char reported_ip[INET_ADDRSTRLEN];
    int parsed = sscanf(msg->data, "%s %d %d", reported_ip, &ss->nm_port, &ss->client_port);
    if(parsed != 3) {
        log_message("NM", "ERROR: Failed to parse Storage Server registration data: '%s'", msg->data);
        pthread_mutex_unlock(&nm.lock);
        return;
    }
    
    // Multi-strategy IP detection with priority order:
    // 1. Environment variable override (highest priority)
    // 2. Connection IP from Name Server (most reliable for NAT/VPN)
    // 3. Reported IP from Storage Server (if valid)
    // 4. Fallback to localhost (backwards compatibility)
    
    char final_ip[INET_ADDRSTRLEN];
    const char *strategy_used = "unknown";
    
    // Strategy 1: Check environment variable override (highest priority)
    char *env_ip = getenv("SS_IP");
    if(env_ip && strlen(env_ip) > 0) {
        strncpy(final_ip, env_ip, INET_ADDRSTRLEN - 1);
        final_ip[INET_ADDRSTRLEN - 1] = '\0';
        strategy_used = "SS_IP environment variable";
        
        // Validate the env var IP
        if(!is_valid_ip(final_ip, NULL)) {
            log_message("NM", "WARNING: SS_IP environment variable contains invalid IP: %s, falling back to connection IP", final_ip);
            strategy_used = "connection IP (SS_IP invalid)";
            strncpy(final_ip, connection_ip, INET_ADDRSTRLEN - 1);
            final_ip[INET_ADDRSTRLEN - 1] = '\0';
        }
    } else {
        // Strategy 2: Prefer reported IP if it's valid (Storage Server knows its own IP best)
        // Only use connection IP if reported IP is invalid or localhost
        if(strcmp(reported_ip, "127.0.0.1") != 0 && strcmp(reported_ip, "::1") != 0 && 
           strcmp(reported_ip, "0.0.0.0") != 0 && is_valid_ip(reported_ip, NULL)) {
            strncpy(final_ip, reported_ip, INET_ADDRSTRLEN - 1);
            final_ip[INET_ADDRSTRLEN - 1] = '\0';
            strategy_used = "reported IP from Storage Server";
        } else {
            // Strategy 3: Use connection IP (most reliable for NAT/VPN scenarios)
            // This is the IP the Name Server actually sees from the connection
            if(strcmp(connection_ip, "127.0.0.1") != 0 && strcmp(connection_ip, "::1") != 0 && 
               strcmp(connection_ip, "0.0.0.0") != 0) {
                strncpy(final_ip, connection_ip, INET_ADDRSTRLEN - 1);
                final_ip[INET_ADDRSTRLEN - 1] = '\0';
                strategy_used = "connection IP (getpeername)";
            } else {
                // Strategy 4: Fallback to localhost (backwards compatibility for single-device setup)
                strncpy(final_ip, "127.0.0.1", INET_ADDRSTRLEN - 1);
                strategy_used = "localhost fallback (single-device mode)";
            }
        }
    }
    
    // Final validation
    if(!is_valid_ip(final_ip, NULL)) {
        log_message("NM", "ERROR: Invalid IP detected after all strategies: %s, using localhost", final_ip);
        strncpy(final_ip, "127.0.0.1", INET_ADDRSTRLEN - 1);
        strategy_used = "localhost (validation failed)";
    }
    
    // Store the validated IP
    strncpy(ss->ip, final_ip, INET_ADDRSTRLEN - 1);
    ss->ip[INET_ADDRSTRLEN - 1] = '\0';
    
    // Detect single-device mode (all IPs are localhost)
    int single_device_mode = (strcmp(final_ip, "127.0.0.1") == 0 || strcmp(final_ip, "::1") == 0) &&
                              (strcmp(connection_ip, "127.0.0.1") == 0 || strcmp(connection_ip, "::1") == 0);
    if(single_device_mode && nm.ss_count == 0) {
        log_message("NM", "Single-device mode detected: All components running on localhost (127.0.0.1)");
    }
    
    ss->is_active = 1;
    ss->num_paths = 0;
    ss->last_heartbeat = time(NULL); // Initialize heartbeat

    log_message("NM", "Storage Server registered: IP=%s (strategy: %s, reported=%s, connection=%s), nm_port=%d, client_port=%d%s",
                ss->ip, strategy_used, reported_ip, connection_ip, ss->nm_port, ss->client_port,
                single_device_mode ? " [single-device mode]" : "");

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    // Send back the IP we're storing (so SS can verify/update if needed)
    sprintf(response.data, "%d %s", nm.ss_count, ss->ip);
    send_complete_message(client_sock, &response);

    nm.ss_count++;
    pthread_mutex_unlock(&nm.lock);
}

void handle_register_client(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    getpeername(client_sock, (struct sockaddr*)&addr, &addr_len);
    char actual_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr.sin_addr, actual_ip, sizeof(actual_ip));
    int actual_port = ntohs(addr.sin_port);

    // Check if user already exists in registry
    int existing_idx = -1;
    for(int i = 0; i < nm.client_count; i++) {
        if(strcmp(nm.clients[i].username, msg->username) == 0) {
            existing_idx = i;
            break;
        }
    }

    if(existing_idx != -1) {
        // Existing user reconnecting - update connection info and mark active
        ClientInfo *client = &nm.clients[existing_idx];
        sscanf(msg->data, "%s %d", client->ip, &client->port);
        client->is_active = 1;

        log_message("NM", "User reconnected: %s (reported: %s:%d, actual: %s:%d)",
                    client->username, client->ip, client->port, actual_ip, actual_port);
    } else {
        // New user - add to registry
        if(nm.client_count >= MAX_CLIENTS) {
            Message response;
            memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Maximum clients limit reached");
            send_complete_message(client_sock, &response);
            pthread_mutex_unlock(&nm.lock);
            return;
        }

        ClientInfo *client = &nm.clients[nm.client_count];
        sscanf(msg->data, "%s %d", client->ip, &client->port);
        strcpy(client->username, msg->username);
        client->is_active = 1;

        nm.client_count++;

        log_message("NM", "New user registered: %s (reported: %s:%d, actual: %s:%d)",
                    client->username, client->ip, client->port, actual_ip, actual_port);
    }

    // Save updated client registry
    save_clients();

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, "Registration successful"); // Set clear success message
    send_complete_message(client_sock, &response);

    pthread_mutex_unlock(&nm.lock);
}

void handle_create(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    // Get client connection info
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    getpeername(client_sock, (struct sockaddr*)&addr, &addr_len);
    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr.sin_addr, client_ip, sizeof(client_ip));
    int client_port = ntohs(addr.sin_port);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Check if this is an existing file report from SS
    int is_existing_file = (strstr(msg->data, "EXISTING_FILE") != NULL);

    if(is_existing_file) {
        // Parse file size from message
        long file_size = 0;
        sscanf(msg->data, "EXISTING_FILE %ld", &file_size);

        // Check if file already exists in metadata
        int existing_idx = trie_search(nm.file_trie, msg->filename);
        if(existing_idx != -1) {
            // File already tracked, just update size
            nm.files[existing_idx].size = file_size;
            save_metadata();

            response.operation = OP_ACK;
            response.error_code = ERR_FILE_EXISTS;
            strcpy(response.data, "File already tracked");
            send_complete_message(client_sock, &response);

            log_message("NM", "Existing file already tracked: %s (size updated: %ld bytes)",
                        msg->filename, file_size);
            pthread_mutex_unlock(&nm.lock);
            return;
        }

        // Find which SS this came from (last registered SS)
        int ss_idx = nm.ss_count - 1;
        if(ss_idx < 0) ss_idx = 0;

        // Add to metadata
        FileMetadata *file = &nm.files[nm.file_count];
        strcpy(file->filename, msg->filename);
        strcpy(file->owner, msg->username);
        file->created = time(NULL);
        file->last_modified = file->created;
        file->last_accessed = file->created;
        strcpy(file->last_accessed_by, msg->username);
        file->size = file_size;
        file->access_count = 0;
        file->ss_index = ss_idx;

        trie_insert(nm.file_trie, msg->filename, nm.file_count);
        ss_add_file(ss_idx, msg->filename);
        nm.file_count++;

        save_metadata();

        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;
        strcpy(response.data, "Existing file registered");
        send_complete_message(client_sock, &response);

        log_message("NM", "Registered existing file: %s from SS%d (%ld bytes)",
                    msg->filename, ss_idx, file_size);

        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Regular file creation (from client)

    // Check if file already exists
    if(trie_search(nm.file_trie, msg->filename) != -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_EXISTS;
        strcpy(response.data, "File already exists");
        send_complete_message(client_sock, &response);
        log_message("NM", "CREATE failed: file exists - %s by %s (%s:%d)",
                    msg->filename, msg->username, client_ip, client_port);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Find a storage server (simple round-robin)
    if(nm.ss_count == 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "No storage servers available");
        send_complete_message(client_sock, &response);
        log_message("NM", "CREATE failed: no storage servers - %s by %s (%s:%d)",
                    msg->filename, msg->username, client_ip, client_port);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    int ss_idx = nm.file_count % nm.ss_count;
    
    // Validate SS index
    if(ss_idx < 0 || ss_idx >= nm.ss_count) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Invalid storage server index");
        send_complete_message(client_sock, &response);
        log_message("NM", "CREATE failed: invalid SS index %d (ss_count=%d) - %s by %s (%s:%d)",
                   ss_idx, nm.ss_count, msg->filename, msg->username, client_ip, client_port);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Parse folder path from filename if present (e.g., "folder/file.txt" or "folder/subfolder/file.txt")
    char actual_filename[MAX_FILENAME];
    char folder_path[MAX_PATH_LENGTH] = "";
    char *slash_pos = strrchr(msg->filename, '/'); // Use LAST slash for nested paths

    if(slash_pos) {
        // Extract folder path (everything before last slash)
        int folder_len = slash_pos - msg->filename;
        strncpy(folder_path, msg->filename, folder_len);
        folder_path[folder_len] = '\0';
        // Extract filename (everything after last slash)
        strcpy(actual_filename, slash_pos + 1);
    } else {
        // No folder - backward compatible with existing CREATE command
        folder_path[0] = '\0';
        strcpy(actual_filename, msg->filename);
    }

    // Forward to storage server FIRST - only create metadata after SS confirms success
    StorageServerInfo *ss = &nm.storage_servers[ss_idx];
    log_message("NM", "Connecting to SS%d at %s:%d for CREATE %s", ss_idx, ss->ip, ss->nm_port, actual_filename);
    
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    set_socket_timeout(ss_sock, 10); // 10 second timeout
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss->nm_port);
    inet_pton(AF_INET, ss->ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        // Create message with actual filename and folder path info
        Message ss_msg = *msg;
        strcpy(ss_msg.filename, actual_filename);
        memset(ss_msg.data, 0, MAX_BUFFER_SIZE); // Clear data first
        if(folder_path[0] != '\0') {
            strcpy(ss_msg.data, folder_path); // Pass folder path to SS
        }
        if(send_complete_message(ss_sock, &ss_msg) < 0) {
            log_message("NM", "Failed to send CREATE request to SS%d at %s:%d: %s", ss_idx, ss->ip, ss->nm_port, strerror(errno));
            memset(&response, 0, sizeof(Message)); // Ensure clean response
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Failed to communicate with storage server");
        } else {
            int recv_bytes = recv_complete_message(ss_sock, &response);
            if(recv_bytes <= 0) {
                log_message("NM", "Failed to receive CREATE response from SS%d: %s", ss_idx, recv_bytes == 0 ? "Connection closed" : strerror(errno));
                memset(&response, 0, sizeof(Message)); // Re-initialize
                response.operation = OP_ERROR;
                response.error_code = ERR_SERVER_ERROR;
                strcpy(response.data, "Storage server connection lost");
            } else {
                // Handle both success and error responses from Storage Server
                if(response.error_code == ERR_SUCCESS) {
                    // Storage Server confirmed success - NOW create metadata
                    FileMetadata *file = &nm.files[nm.file_count];
                    strcpy(file->filename, actual_filename);
                    strcpy(file->folder_path, folder_path);
                    strcpy(file->owner, msg->username);
                    file->created = time(NULL);
                    file->last_modified = file->created;
                    file->last_accessed = file->created;
                    strcpy(file->last_accessed_by, msg->username);
                    file->size = 0;
                    file->access_count = 0;
                    file->ss_index = ss_idx;
                    // Assign replica SS (round-robin, next SS after primary)
                    if(nm.ss_count > 1) {
                        file->replica_ss_index = (ss_idx + 1) % nm.ss_count;
                    } else {
                        file->replica_ss_index = -1; // No replica available
                    }

                    trie_insert(nm.file_trie, actual_filename, nm.file_count);
                    ss_add_file(ss_idx, actual_filename);
                    nm.file_count++;

                    // If folder path exists, ensure folder is registered
                    if(folder_path[0] != '\0') {
                        // Check if folder already exists
                        int folder_exists = 0;
                        for(int i = 0; i < nm.folder_count; i++) {
                            if(strcmp(nm.folders[i].folder_path, folder_path) == 0) {
                                folder_exists = 1;
                                break;
                            }
                        }
                        if(!folder_exists && nm.folder_count < MAX_FILES) {
                            FolderMetadata *folder = &nm.folders[nm.folder_count++];
                            strcpy(folder->folder_path, folder_path);
                            strcpy(folder->owner, msg->username);
                            folder->created = time(NULL);
                        }
                    }

                    save_metadata();
                    
                    // Always set a clean success message (don't trust SS response.data which might contain log messages)
                    memset(response.data, 0, MAX_BUFFER_SIZE);
                    strcpy(response.data, "File Created Successfully!");
                    // Ensure operation is OP_ACK for success
                    response.operation = OP_ACK;
                    response.error_code = ERR_SUCCESS;
                } else {
                    // Storage Server returned an error - don't create metadata
                    // Ensure we have a proper error message
                    if(response.data[0] == '\0') {
                        strcpy(response.data, "Storage server error");
                    }
                    // Ensure operation is OP_ERROR
                    response.operation = OP_ERROR;
                }
            }
        }
        close(ss_sock);
    } else {
        log_message("NM", "Failed to connect to SS%d at %s:%d for CREATE %s: %s", ss_idx, ss->ip, ss->nm_port, actual_filename, strerror(errno));
        memset(&response, 0, sizeof(Message)); // Re-initialize to ensure clean response
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to connect to storage server");
    }

    // Ensure response.data is always null-terminated and valid before sending
    response.data[MAX_BUFFER_SIZE - 1] = '\0';
    
    send_complete_message(client_sock, &response);

    // Log with verification of SS info
    if(ss_idx >= 0 && ss_idx < nm.ss_count) {
        log_message("NM", "File created: %s by %s (%s:%d) on SS%d (IP=%s, client_port=%d)",
                    msg->filename, msg->username, client_ip, client_port,
                    ss_idx, nm.storage_servers[ss_idx].ip, nm.storage_servers[ss_idx].client_port);
    } else {
        log_message("NM", "ERROR: Invalid ss_idx %d for file %s (ss_count=%d)", ss_idx, msg->filename, nm.ss_count);
    }

    pthread_mutex_unlock(&nm.lock);
}

void handle_delete(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    getpeername(client_sock, (struct sockaddr*)&addr, &addr_len);
    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr.sin_addr, client_ip, sizeof(client_ip));
    int client_port = ntohs(addr.sin_port);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        log_message("NM", "DELETE failed: file not found - %s by %s (%s:%d)",
                    msg->filename, msg->username, client_ip, client_port);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    // Only owner can delete
    if(strcmp(file->owner, msg->username) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Only the owner can delete the file");
        send_complete_message(client_sock, &response);
        log_message("NM", "DELETE failed: permission denied - %s by %s (%s:%d)",
                    msg->filename, msg->username, client_ip, client_port);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    int ss_idx = file->ss_index;
    
    // Validate SS index
    if(ss_idx < 0 || ss_idx >= nm.ss_count) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Invalid storage server index");
        send_complete_message(client_sock, &response);
        log_message("NM", "DELETE failed: invalid SS index %d (ss_count=%d) - %s by %s (%s:%d)",
                   ss_idx, nm.ss_count, msg->filename, msg->username, client_ip, client_port);
        pthread_mutex_unlock(&nm.lock);
        return;
    }
    
    char filename_copy[MAX_FILENAME];
    strcpy(filename_copy, msg->filename);

    // Forward delete to storage server
    StorageServerInfo *ss = &nm.storage_servers[ss_idx];
    log_message("NM", "Connecting to SS%d at %s:%d for DELETE %s", ss_idx, ss->ip, ss->client_port, filename_copy);
    
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    set_socket_timeout(ss_sock, 10); // 10 second timeout
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss->client_port);
    inet_pton(AF_INET, ss->ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        if(send_complete_message(ss_sock, msg) < 0) {
            log_message("NM", "Failed to send DELETE request to SS%d: %s", ss_idx, strerror(errno));
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Failed to communicate with storage server");
            send_complete_message(client_sock, &response);
            pthread_mutex_unlock(&nm.lock);
            return;
        }
        Message ss_response;
        int recv_bytes = recv_complete_message(ss_sock, &ss_response);
        close(ss_sock);

        if(recv_bytes <= 0) {
            log_message("NM", "Failed to receive DELETE response from SS%d: %s", ss_idx, recv_bytes == 0 ? "Connection closed" : strerror(errno));
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Storage server connection lost");
            send_complete_message(client_sock, &response);
            pthread_mutex_unlock(&nm.lock);
            return;
        }

        if(ss_response.error_code == ERR_SUCCESS) {
            trie_delete(nm.file_trie, filename_copy);
            ss_remove_file(ss_idx, filename_copy);

            for(int i = idx; i < nm.file_count - 1; i++) {
                nm.files[i] = nm.files[i + 1];
            }
            nm.file_count--;

            nm.file_trie = create_trie_node();
            nm.cache_count = 0;
            for(int i = 0; i < nm.file_count; i++) {
                trie_insert(nm.file_trie, nm.files[i].filename, i);
            }

            save_metadata();

            log_message("NM", "File deleted: %s by %s (%s:%d) from SS%d (%s:%d)",
                        filename_copy, msg->username, client_ip, client_port,
                        ss_idx, ss->ip, ss->client_port);

            response.operation = OP_ACK;
            response.error_code = ERR_SUCCESS;
            sprintf(response.data, "File '%s' deleted successfully!", filename_copy);
        } else {
            response.operation = OP_ERROR;
            response.error_code = ss_response.error_code;
            strcpy(response.data, ss_response.data);
        }
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to connect to storage server");
    }

    send_complete_message(client_sock, &response);
    pthread_mutex_unlock(&nm.lock);
}

// Forward declaration
void update_file_size(const char *filename);

void handle_view(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    char result[MAX_BUFFER_SIZE] = "";
    int show_all = (msg->flags & 1);
    int show_details = (msg->flags & 2);

    if(show_details) {
        strcat(result, "---------------------------------------------------------\n");
        strcat(result, "| Filename | Words | Chars | Last Access Time | Owner |\n");
        strcat(result, "|----------|-------|-------|------------------|-------|\n");

        for(int i = 0; i < nm.file_count; i++) {
            update_file_size(nm.files[i].filename);
        }
    }

    // First pass: Show root-level files (BACKWARDS COMPATIBLE - preserves existing behavior)
    for(int i = 0; i < nm.file_count; i++) {
        // Only show root-level files (files with empty folder_path)
        // BACKWARDS COMPATIBILITY: This logic unchanged - VIEW without -a works exactly as before
        if(nm.files[i].folder_path[0] != '\0') {
            continue; // Skip files in folders
        }

        int has_access = check_permission(nm.files[i].filename, msg->username, ACCESS_READ);

        if(show_all || has_access) {
            if(show_details) {
                char time_str[32];
                time_t access_time = nm.files[i].last_accessed;
                if(access_time == 0) access_time = nm.files[i].created;
                struct tm *tm_info = localtime(&access_time);
                strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M", tm_info);

                long word_count = 0;
                if(nm.files[i].size > 0) {
                    int ss_idx = nm.files[i].ss_index;
                    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
                    set_socket_timeout(ss_sock, 10); // 10 second timeout
                    struct sockaddr_in ss_addr;
                    ss_addr.sin_family = AF_INET;
                    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
                    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

                    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
                        Message count_msg;
                        count_msg.operation = OP_INFO;
                        strcpy(count_msg.filename, nm.files[i].filename);
                        strcpy(count_msg.data, "GET_WORD_COUNT");

                        send_complete_message(ss_sock, &count_msg);
                        Message count_response;
                        recv_complete_message(ss_sock, &count_response);

                        if(count_response.error_code == ERR_SUCCESS) {
                            sscanf(count_response.data, "%ld", &word_count);
                        }
                        close(ss_sock);
                    }
                }

                char line[256];
                sprintf(line, "| %-8s | %5ld | %5ld | %16s | %5s |\n",
                        nm.files[i].filename,
                        word_count,
                        nm.files[i].size,
                        time_str,
                        nm.files[i].owner);
                strcat(result, line);
            } else {
                strcat(result, "--> ");
                strcat(result, nm.files[i].filename);
                strcat(result, "\n");
            }
        }
    }

    // Second pass: Add folder files when -a flag is present (NEW FUNCTIONALITY)
    // BACKWARDS COMPATIBILITY: This only runs when show_all is true, so existing behavior unchanged
    if(show_all) {
        for(int i = 0; i < nm.file_count; i++) {
            // Skip root files (already shown in first pass)
            if(nm.files[i].folder_path[0] == '\0') {
                continue;
            }

            // VIEW -a shows ALL files on system, including those without access
            // (consistent with root file behavior where show_all bypasses access check)

            if(show_details) {
                char time_str[32];
                time_t access_time = nm.files[i].last_accessed;
                if(access_time == 0) access_time = nm.files[i].created;
                struct tm *tm_info = localtime(&access_time);
                strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M", tm_info);

                long word_count = 0;
                if(nm.files[i].size > 0) {
                    int ss_idx = nm.files[i].ss_index;
                    // Use replica if primary is down
                    if(!nm.storage_servers[ss_idx].is_active &&
                       nm.files[i].replica_ss_index >= 0 &&
                       nm.files[i].replica_ss_index < nm.ss_count &&
                       nm.storage_servers[nm.files[i].replica_ss_index].is_active) {
                        ss_idx = nm.files[i].replica_ss_index;
                    }

                    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
                    set_socket_timeout(ss_sock, 10); // 10 second timeout
                    struct sockaddr_in ss_addr;
                    ss_addr.sin_family = AF_INET;
                    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
                    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

                    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
                        Message count_msg;
                        count_msg.operation = OP_INFO;
                        strcpy(count_msg.filename, nm.files[i].filename);
                        strcpy(count_msg.data, "GET_WORD_COUNT");
                        // Include folder path in data for SS to locate file
                        if(nm.files[i].folder_path[0] != '\0') {
                            strcat(count_msg.data, " ");
                            strncat(count_msg.data, nm.files[i].folder_path, MAX_BUFFER_SIZE - strlen(count_msg.data) - 1);
                        }

                        send_complete_message(ss_sock, &count_msg);
                        Message count_response;
                        recv_complete_message(ss_sock, &count_response);

                        if(count_response.error_code == ERR_SUCCESS) {
                            sscanf(count_response.data, "%ld", &word_count);
                        }
                        close(ss_sock);
                    }
                }

                // Display folder file with folder path in filename column
                char display_name[MAX_FILENAME + MAX_PATH_LENGTH];
                sprintf(display_name, "%s/%s", nm.files[i].folder_path, nm.files[i].filename);

                char line[512];
                sprintf(line, "| %-24s | %5ld | %5ld | %16s | %5s |\n",
                        display_name,
                        word_count,
                        nm.files[i].size,
                        time_str,
                        nm.files[i].owner);
                strcat(result, line);
            } else {
                // Simple view: show folder path/filename
                strcat(result, "--> ");
                strcat(result, nm.files[i].folder_path);
                strcat(result, "/");
                strcat(result, nm.files[i].filename);
                strcat(result, "\n");
            }
        }
    }

    if(show_details) {
        strcat(result, "---------------------------------------------------------\n");
    }

    Message response;
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strncpy(response.data, result, MAX_BUFFER_SIZE - 1);
    send_complete_message(client_sock, &response);

    pthread_mutex_unlock(&nm.lock);
}

void handle_info(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    if(!check_permission(msg->filename, msg->username, ACCESS_READ)) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Permission denied");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];
    char info[MAX_BUFFER_SIZE];
    char time_str[64];

    sprintf(info, "--> File: %s\n", file->filename);
    sprintf(info + strlen(info), "--> Owner: %s\n", file->owner);

    struct tm *tm_info = localtime(&file->created);
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M", tm_info);
    sprintf(info + strlen(info), "--> Created: %s\n", time_str);

    tm_info = localtime(&file->last_modified);
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M", tm_info);
    sprintf(info + strlen(info), "--> Last Modified: %s\n", time_str);

    sprintf(info + strlen(info), "--> Size: %ld bytes\n", file->size);

    sprintf(info + strlen(info), "--> Access: %s (RW)", file->owner);
    for(int i = 0; i < file->access_count; i++) {
        sprintf(info + strlen(info), ", %s (%s)",
                file->access_list[i].username,
                file->access_list[i].permission == ACCESS_WRITE ? "RW" : "R");
    }
    sprintf(info + strlen(info), "\n");

    tm_info = localtime(&file->last_accessed);
    strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M", tm_info);
    sprintf(info + strlen(info), "--> Last Accessed: %s by %s\n",
            time_str, file->last_accessed_by);

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, info);
    send_complete_message(client_sock, &response);

    pthread_mutex_unlock(&nm.lock);
}

void handle_add_access(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    if(strcmp(file->owner, msg->username) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Permission denied");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    char target_user[MAX_USERNAME];
    int permission;
    sscanf(msg->data, "%s %d", target_user, &permission);

    int found = -1;
    for(int i = 0; i < file->access_count; i++) {
        if(strcmp(file->access_list[i].username, target_user) == 0) {
            found = i;
            break;
        }
    }

    if(found != -1) {
        file->access_list[found].permission = permission;
    } else {
        strcpy(file->access_list[file->access_count].username, target_user);
        file->access_list[file->access_count].permission = permission;
        file->access_count++;
    }

    save_metadata();

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, "Access granted successfully!");
    send_complete_message(client_sock, &response);

    log_message("NM", "Access granted: %s can %s %s",
                target_user,
                permission == ACCESS_WRITE ? "write to" : "read",
                msg->filename);

    pthread_mutex_unlock(&nm.lock);
}

void handle_rem_access(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    if(strcmp(file->owner, msg->username) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Permission denied");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    for(int i = 0; i < file->access_count; i++) {
        if(strcmp(file->access_list[i].username, msg->data) == 0) {
            for(int j = i; j < file->access_count - 1; j++) {
                file->access_list[j] = file->access_list[j + 1];
            }
            file->access_count--;
            break;
        }
    }

    save_metadata();

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, "Access removed successfully!");
    send_complete_message(client_sock, &response);

    pthread_mutex_unlock(&nm.lock);
}

void handle_list_users(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    char result[MAX_BUFFER_SIZE] = "";

    // Show all registered users (from persistent registry)
    if(nm.client_count == 0) {
        strcpy(result, "--> No users registered in the system\n");
    } else {
        for(int i = 0; i < nm.client_count; i++) {
            strcat(result, "--> ");
            strcat(result, nm.clients[i].username);

            // Optionally show if currently active
            // if(nm.clients[i].is_active) {
            //     strcat(result, " (active)");
            // }

            strcat(result, "\n");
        }
    }

    Message response;
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, result);
    send_complete_message(client_sock, &response);

    pthread_mutex_unlock(&nm.lock);
}

void handle_request_access(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    // Check if user already has access
    if(strcmp(file->owner, msg->username) == 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_INVALID_OPERATION;
        strcpy(response.data, "You are already the owner of this file");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Parse requested permission from msg->data first
    int requested_perm = ACCESS_READ;
    if(strstr(msg->data, "-W") != NULL || strstr(msg->data, "WRITE") != NULL) {
        requested_perm = ACCESS_WRITE;
    }

    // Check if user already has access - allow if requesting higher permission
    int existing_perm = ACCESS_NONE;
    for(int i = 0; i < file->access_count; i++) {
        if(strcmp(file->access_list[i].username, msg->username) == 0) {
            existing_perm = file->access_list[i].permission;
            // If user already has the requested permission or higher, reject
            if(existing_perm >= requested_perm) {
                response.operation = OP_ERROR;
                response.error_code = ERR_INVALID_OPERATION;
                if(existing_perm == ACCESS_WRITE) {
                    strcpy(response.data, "You already have write access to this file");
                } else {
                    strcpy(response.data, "You already have read access to this file");
                }
                send_complete_message(client_sock, &response);
                pthread_mutex_unlock(&nm.lock);
                return;
            }
            // If user has lower permission and requesting higher, allow (upgrade request)
            break;
        }
    }

    // Check if request already exists for the same permission level
    for(int i = 0; i < nm.request_count; i++) {
        if(strcmp(nm.requests[i].filename, msg->filename) == 0 &&
           strcmp(nm.requests[i].requester, msg->username) == 0 &&
           nm.requests[i].requested_permission == requested_perm &&
           nm.requests[i].status == 0) { // pending
            response.operation = OP_ERROR;
            response.error_code = ERR_INVALID_OPERATION;
            strcpy(response.data, "You already have a pending request for this permission level");
            send_complete_message(client_sock, &response);
            pthread_mutex_unlock(&nm.lock);
            return;
        }
    }

    // Create new request
    if(nm.request_count >= MAX_REQUESTS) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Maximum requests limit reached");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    AccessRequest *req = &nm.requests[nm.request_count++];
    strcpy(req->filename, msg->filename);
    strcpy(req->requester, msg->username);
    req->requested_permission = requested_perm;
    req->requested_at = time(NULL);
    req->status = 0; // pending

    save_requests();

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    sprintf(response.data, "Access request submitted successfully! Owner: %s", file->owner);
    send_complete_message(client_sock, &response);

    log_message("NM", "Access request: %s requests %s access to %s (owner: %s)",
                msg->username, requested_perm == ACCESS_WRITE ? "write" : "read",
                msg->filename, file->owner);

    pthread_mutex_unlock(&nm.lock);
}

void handle_list_requests(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    char result[MAX_BUFFER_SIZE] = "";
    int found = 0;

    for(int i = 0; i < nm.request_count; i++) {
        if(nm.requests[i].status != 0) continue; // Skip non-pending requests

        // Find file to check ownership
        int idx = trie_search(nm.file_trie, nm.requests[i].filename);
        if(idx == -1) continue;

        FileMetadata *file = &nm.files[idx];
        if(strcmp(file->owner, msg->username) == 0) {
            // This is a request for a file owned by the user
            char time_str[64];
            struct tm *tm_info = localtime(&nm.requests[i].requested_at);
            strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M", tm_info);

            char line[256];
            sprintf(line, "--> File: %s | Requester: %s | Permission: %s | Requested: %s\n",
                    nm.requests[i].filename,
                    nm.requests[i].requester,
                    nm.requests[i].requested_permission == ACCESS_WRITE ? "WRITE" : "READ",
                    time_str);
            strcat(result, line);
            found = 1;
        }
    }

    if(!found) {
        strcpy(result, "--> No pending access requests for your files\n");
    }

    Message response;
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, result);
    send_complete_message(client_sock, &response);

    pthread_mutex_unlock(&nm.lock);
}

void handle_approve_request(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse filename and requester from msg->data
    char filename[MAX_FILENAME];
    char requester[MAX_USERNAME];
    if(sscanf(msg->data, "%s %s", filename, requester) != 2) {
        response.operation = OP_ERROR;
        response.error_code = ERR_INVALID_COMMAND;
        strcpy(response.data, "Invalid format. Use: <filename> <requester>");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Find the request
    int req_idx = -1;
    for(int i = 0; i < nm.request_count; i++) {
        if(strcmp(nm.requests[i].filename, filename) == 0 &&
           strcmp(nm.requests[i].requester, requester) == 0 &&
           nm.requests[i].status == 0) { // pending
            req_idx = i;
            break;
        }
    }

    if(req_idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "Request not found or already processed");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Verify ownership
    int file_idx = trie_search(nm.file_trie, filename);
    if(file_idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[file_idx];
    if(strcmp(file->owner, msg->username) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Only the file owner can approve requests");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Grant access using existing logic
    AccessRequest *req = &nm.requests[req_idx];
    int found = -1;
    for(int i = 0; i < file->access_count; i++) {
        if(strcmp(file->access_list[i].username, requester) == 0) {
            found = i;
            break;
        }
    }

    if(found != -1) {
        file->access_list[found].permission = req->requested_permission;
    } else {
        if(file->access_count >= MAX_ACCESS_LIST) {
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Maximum access list size reached");
            send_complete_message(client_sock, &response);
            pthread_mutex_unlock(&nm.lock);
            return;
        }
        strcpy(file->access_list[file->access_count].username, requester);
        file->access_list[file->access_count].permission = req->requested_permission;
        file->access_count++;
    }

    // Mark request as approved
    req->status = 1; // approved

    save_metadata();
    save_requests();

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    sprintf(response.data, "Access request approved! %s now has %s access to %s",
            requester, req->requested_permission == ACCESS_WRITE ? "write" : "read", filename);
    send_complete_message(client_sock, &response);

    log_message("NM", "Access request approved: %s granted %s access to %s by %s",
                requester, req->requested_permission == ACCESS_WRITE ? "write" : "read",
                filename, msg->username);

    pthread_mutex_unlock(&nm.lock);
}

void handle_reject_request(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse filename and requester from msg->data
    char filename[MAX_FILENAME];
    char requester[MAX_USERNAME];
    if(sscanf(msg->data, "%s %s", filename, requester) != 2) {
        response.operation = OP_ERROR;
        response.error_code = ERR_INVALID_COMMAND;
        strcpy(response.data, "Invalid format. Use: <filename> <requester>");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Find the request
    int req_idx = -1;
    for(int i = 0; i < nm.request_count; i++) {
        if(strcmp(nm.requests[i].filename, filename) == 0 &&
           strcmp(nm.requests[i].requester, requester) == 0 &&
           nm.requests[i].status == 0) { // pending
            req_idx = i;
            break;
        }
    }

    if(req_idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "Request not found or already processed");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Verify ownership
    int file_idx = trie_search(nm.file_trie, filename);
    if(file_idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[file_idx];
    if(strcmp(file->owner, msg->username) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Only the file owner can reject requests");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Mark request as rejected
    nm.requests[req_idx].status = 2; // rejected

    save_requests();

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    sprintf(response.data, "Access request rejected for %s", requester);
    send_complete_message(client_sock, &response);

    log_message("NM", "Access request rejected: %s denied access to %s by %s",
                requester, filename, msg->username);

    pthread_mutex_unlock(&nm.lock);
}

void handle_checkpoint(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    // Check permission (read access required)
    if(!check_permission(msg->filename, msg->username, ACCESS_READ)) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Permission denied");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Parse checkpoint tag from msg->data
    char checkpoint_tag[MAX_FILENAME];
    strncpy(checkpoint_tag, msg->data, MAX_FILENAME - 1);
    checkpoint_tag[MAX_FILENAME - 1] = '\0';

    // Check if checkpoint tag already exists
    for(int i = 0; i < file->checkpoint_count; i++) {
        if(strcmp(file->checkpoints[i].tag, checkpoint_tag) == 0) {
            response.operation = OP_ERROR;
            response.error_code = ERR_FILE_EXISTS;
            strcpy(response.data, "Checkpoint tag already exists");
            send_complete_message(client_sock, &response);
            pthread_mutex_unlock(&nm.lock);
            return;
        }
    }

    // Check limit
    if(file->checkpoint_count >= MAX_CHECKPOINTS) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Maximum checkpoints limit reached");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Forward to storage server
    int ss_idx = file->ss_index;
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    set_socket_timeout(ss_sock, 10); // 10 second timeout
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        Message ss_msg;
        ss_msg.operation = OP_CHECKPOINT;
        strcpy(ss_msg.filename, msg->filename);
        strcpy(ss_msg.username, msg->username);
        strcpy(ss_msg.data, checkpoint_tag);

        if(send_complete_message(ss_sock, &ss_msg) < 0) {
            log_message("NM", "Failed to send CHECKPOINT request to SS%d: %s", ss_idx, strerror(errno));
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Failed to communicate with storage server");
        } else {
            Message ss_response;
            int recv_bytes = recv_complete_message(ss_sock, &ss_response);
            close(ss_sock);

            if(recv_bytes <= 0) {
                log_message("NM", "Failed to receive CHECKPOINT response from SS%d: %s", ss_idx, recv_bytes == 0 ? "Connection closed" : strerror(errno));
                response.operation = OP_ERROR;
                response.error_code = ERR_SERVER_ERROR;
                strcpy(response.data, "Storage server connection lost");
            } else if(ss_response.error_code == ERR_SUCCESS) {
                // Parse size from response
                long checkpoint_size = 0;
                sscanf(ss_response.data, "%ld", &checkpoint_size);

                // Add checkpoint to metadata
                CheckpointMetadata *cp = &file->checkpoints[file->checkpoint_count++];
                strcpy(cp->tag, checkpoint_tag);
                cp->created = time(NULL);
                strcpy(cp->created_by, msg->username);
                cp->size = checkpoint_size;

                save_metadata();

                response.operation = OP_ACK;
                response.error_code = ERR_SUCCESS;
                sprintf(response.data, "Checkpoint '%s' created successfully!", checkpoint_tag);
            } else {
                response.operation = OP_ERROR;
                response.error_code = ss_response.error_code;
                strcpy(response.data, ss_response.data);
            }
        }
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to connect to storage server");
    }

    send_complete_message(client_sock, &response);
    log_message("NM", "Checkpoint created: %s for %s by %s", checkpoint_tag, msg->filename, msg->username);
    pthread_mutex_unlock(&nm.lock);
}

void handle_view_checkpoint(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    // Check permission
    if(!check_permission(msg->filename, msg->username, ACCESS_READ)) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Permission denied");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Parse checkpoint tag from msg->data
    char checkpoint_tag[MAX_FILENAME];
    strncpy(checkpoint_tag, msg->data, MAX_FILENAME - 1);
    checkpoint_tag[MAX_FILENAME - 1] = '\0';

    // Find checkpoint
    int cp_idx = -1;
    for(int i = 0; i < file->checkpoint_count; i++) {
        if(strcmp(file->checkpoints[i].tag, checkpoint_tag) == 0) {
            cp_idx = i;
            break;
        }
    }

    if(cp_idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "Checkpoint not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Forward to storage server
    int ss_idx = file->ss_index;
    pthread_mutex_unlock(&nm.lock);

    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    set_socket_timeout(ss_sock, 10); // 10 second timeout
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        Message ss_msg;
        ss_msg.operation = OP_VIEWCHECKPOINT;
        strcpy(ss_msg.filename, msg->filename);
        strcpy(ss_msg.username, msg->username);
        strcpy(ss_msg.data, checkpoint_tag);

        if(send_complete_message(ss_sock, &ss_msg) < 0) {
            log_message("NM", "Failed to send VIEWCHECKPOINT request to SS%d: %s", ss_idx, strerror(errno));
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Failed to communicate with storage server");
            send_complete_message(client_sock, &response);
        } else {
            Message ss_response;
            int recv_bytes = recv_complete_message(ss_sock, &ss_response);
            close(ss_sock);

            if(recv_bytes <= 0) {
                log_message("NM", "Failed to receive VIEWCHECKPOINT response from SS%d: %s", ss_idx, recv_bytes == 0 ? "Connection closed" : strerror(errno));
                response.operation = OP_ERROR;
                response.error_code = ERR_SERVER_ERROR;
                strcpy(response.data, "Storage server connection lost");
                send_complete_message(client_sock, &response);
            } else {
                send_complete_message(client_sock, &ss_response);
            }
        }
    } else {
        log_message("NM", "Failed to connect to SS%d for VIEWCHECKPOINT: %s", ss_idx, strerror(errno));
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to connect to storage server");
        send_complete_message(client_sock, &response);
    }
}

void handle_revert(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    // Check permission (write access required)
    if(!check_permission(msg->filename, msg->username, ACCESS_WRITE)) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Permission denied");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Parse checkpoint tag from msg->data
    char checkpoint_tag[MAX_FILENAME];
    strncpy(checkpoint_tag, msg->data, MAX_FILENAME - 1);
    checkpoint_tag[MAX_FILENAME - 1] = '\0';

    // Find checkpoint
    int cp_idx = -1;
    for(int i = 0; i < file->checkpoint_count; i++) {
        if(strcmp(file->checkpoints[i].tag, checkpoint_tag) == 0) {
            cp_idx = i;
            break;
        }
    }

    if(cp_idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "Checkpoint not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Forward to storage server
    int ss_idx = file->ss_index;
    pthread_mutex_unlock(&nm.lock);

    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    set_socket_timeout(ss_sock, 10); // 10 second timeout
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        Message ss_msg;
        ss_msg.operation = OP_REVERT;
        strcpy(ss_msg.filename, msg->filename);
        strcpy(ss_msg.username, msg->username);
        // Include folder path and checkpoint tag: "FOLDER|folder_path|TAG|checkpoint_tag"
        if(file->folder_path[0] != '\0') {
            sprintf(ss_msg.data, "FOLDER|%s|TAG|%s", file->folder_path, checkpoint_tag);
        } else {
            sprintf(ss_msg.data, "FOLDER||TAG|%s", checkpoint_tag);
        }

        send_complete_message(ss_sock, &ss_msg);
        Message ss_response;
        recv_complete_message(ss_sock, &ss_response);
        close(ss_sock);

        if(ss_response.error_code == ERR_SUCCESS) {
            // Update file metadata
            pthread_mutex_lock(&nm.lock);
            file->last_modified = time(NULL);
            strcpy(file->last_accessed_by, msg->username);
            save_metadata();
            pthread_mutex_unlock(&nm.lock);
        }

        send_complete_message(client_sock, &ss_response);
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to connect to storage server");
        send_complete_message(client_sock, &response);
    }
}

void handle_list_checkpoints(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    // Check permission
    if(!check_permission(msg->filename, msg->username, ACCESS_READ)) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Permission denied");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    char result[MAX_BUFFER_SIZE] = "";
    if(file->checkpoint_count == 0) {
        strcpy(result, "--> No checkpoints found for this file\n");
    } else {
        for(int i = 0; i < file->checkpoint_count; i++) {
            char time_str[64];
            struct tm *tm_info = localtime(&file->checkpoints[i].created);
            strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M", tm_info);

            char line[256];
            sprintf(line, "--> Tag: %s | Created: %s | By: %s | Size: %ld bytes\n",
                    file->checkpoints[i].tag,
                    time_str,
                    file->checkpoints[i].created_by,
                    file->checkpoints[i].size);
            strcat(result, line);
        }
    }

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, result);
    send_complete_message(client_sock, &response);

    pthread_mutex_unlock(&nm.lock);
}

void handle_create_folder(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse folder path from msg->data or msg->filename
    char folder_path[MAX_PATH_LENGTH];
    if(msg->data[0] != '\0') {
        strncpy(folder_path, msg->data, MAX_PATH_LENGTH - 1);
        folder_path[MAX_PATH_LENGTH - 1] = '\0';
    } else {
        strncpy(folder_path, msg->filename, MAX_PATH_LENGTH - 1);
        folder_path[MAX_PATH_LENGTH - 1] = '\0';
    }

    // Validate folder path (no empty, no leading/trailing slashes)
    if(folder_path[0] == '\0' || folder_path[0] == '/' ||
       folder_path[strlen(folder_path)-1] == '/') {
        response.operation = OP_ERROR;
        response.error_code = ERR_INVALID_COMMAND;
        strcpy(response.data, "Invalid folder path");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Check if folder already exists
    for(int i = 0; i < nm.folder_count; i++) {
        if(strcmp(nm.folders[i].folder_path, folder_path) == 0) {
            response.operation = OP_ERROR;
            response.error_code = ERR_FILE_EXISTS;
            strcpy(response.data, "Folder already exists");
            send_complete_message(client_sock, &response);
            pthread_mutex_unlock(&nm.lock);
            return;
        }
    }

    // Create folder entry
    if(nm.folder_count >= MAX_FILES) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Maximum folders limit reached");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FolderMetadata *folder = &nm.folders[nm.folder_count++];
    strcpy(folder->folder_path, folder_path);
    strcpy(folder->owner, msg->username);
    folder->created = time(NULL);

    // Forward to storage server to create directory
    if(nm.ss_count > 0) {
        int ss_idx = 0; // Use first SS for folder creation
        int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
        set_socket_timeout(ss_sock, 10); // 10 second timeout
        struct sockaddr_in ss_addr;
        ss_addr.sin_family = AF_INET;
        ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
        inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

        if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
            Message ss_msg;
            ss_msg.operation = OP_CREATEFOLDER;
            strcpy(ss_msg.username, msg->username);
            strcpy(ss_msg.data, folder_path);
            send_complete_message(ss_sock, &ss_msg);
            Message ss_response;
            recv_complete_message(ss_sock, &ss_response);
            close(ss_sock);
        }
    }

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    sprintf(response.data, "Folder '%s' created successfully!", folder_path);
    send_complete_message(client_sock, &response);

    log_message("NM", "Folder created: %s by %s", folder_path, msg->username);
    pthread_mutex_unlock(&nm.lock);
}

void handle_move(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse folder path from filename if present (e.g., "folder/file.txt" or "folder/subfolder/file.txt")
    char actual_filename[MAX_FILENAME];
    char folder_path_from_filename[MAX_PATH_LENGTH] = "";
    char *slash_pos = strrchr(msg->filename, '/'); // Use LAST slash for nested paths
    if(slash_pos) {
        int folder_len = slash_pos - msg->filename;
        strncpy(folder_path_from_filename, msg->filename, folder_len);
        folder_path_from_filename[folder_len] = '\0';
        strcpy(actual_filename, slash_pos + 1);
    } else {
        strcpy(actual_filename, msg->filename);
    }

    int idx = trie_search(nm.file_trie, actual_filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Verify folder path matches if folder was specified in filename
    if(folder_path_from_filename[0] != '\0' &&
       strcmp(nm.files[idx].folder_path, folder_path_from_filename) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found in specified folder");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    // Check permission (owner only)
    if(strcmp(file->owner, msg->username) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Only the file owner can move files");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Parse target folder from msg->data
    char target_folder[MAX_PATH_LENGTH];
    strncpy(target_folder, msg->data, MAX_PATH_LENGTH - 1);
    target_folder[MAX_PATH_LENGTH - 1] = '\0';

    // Validate target folder exists (or create it)
    int folder_exists = 0;
    for(int i = 0; i < nm.folder_count; i++) {
        if(strcmp(nm.folders[i].folder_path, target_folder) == 0) {
            folder_exists = 1;
            break;
        }
    }

    if(!folder_exists && target_folder[0] != '\0') {
        // Create folder if it doesn't exist
        if(nm.folder_count < MAX_FILES) {
            FolderMetadata *folder = &nm.folders[nm.folder_count++];
            strcpy(folder->folder_path, target_folder);
            strcpy(folder->owner, msg->username);
            folder->created = time(NULL);
        }
    }

    // Save old folder path before updating
    char old_folder_path[MAX_PATH_LENGTH];
    strcpy(old_folder_path, file->folder_path);

    // Update file's folder path
    strcpy(file->folder_path, target_folder);

    // Forward to storage server to move file physically
    int ss_idx = file->ss_index;
    pthread_mutex_unlock(&nm.lock);

    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    set_socket_timeout(ss_sock, 10); // 10 second timeout
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        Message ss_msg;
        ss_msg.operation = OP_MOVE;
        strcpy(ss_msg.filename, actual_filename); // Send actual filename, not full path
        strcpy(ss_msg.username, msg->username);
        // Format: "OLD_FOLDER|old_path|NEW_FOLDER|new_path" or just "new_path" if old is empty
        if(old_folder_path[0] != '\0') {
            sprintf(ss_msg.data, "OLD_FOLDER|%s|NEW_FOLDER|%s", old_folder_path, target_folder);
        } else {
            sprintf(ss_msg.data, "OLD_FOLDER||NEW_FOLDER|%s", target_folder);
        }
        send_complete_message(ss_sock, &ss_msg);
        Message ss_response;
        recv_complete_message(ss_sock, &ss_response);
        close(ss_sock);

        if(ss_response.error_code == ERR_SUCCESS) {
            pthread_mutex_lock(&nm.lock);
            save_metadata();
            pthread_mutex_unlock(&nm.lock);
        }

        send_complete_message(client_sock, &ss_response);
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to connect to storage server");
        send_complete_message(client_sock, &response);
    }
}

void handle_view_folder(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse folder path from msg->data or msg->filename
    char folder_path[MAX_PATH_LENGTH];
    if(msg->data[0] != '\0') {
        strncpy(folder_path, msg->data, MAX_PATH_LENGTH - 1);
        folder_path[MAX_PATH_LENGTH - 1] = '\0';
    } else {
        strncpy(folder_path, msg->filename, MAX_PATH_LENGTH - 1);
        folder_path[MAX_PATH_LENGTH - 1] = '\0';
    }

    char result[MAX_BUFFER_SIZE] = "";
    int found = 0;

    for(int i = 0; i < nm.file_count; i++) {
        int has_access = check_permission(nm.files[i].filename, msg->username, ACCESS_READ);
        if(!has_access) continue;

        // Check if file is in the requested folder
        if(strcmp(nm.files[i].folder_path, folder_path) == 0) {
            strcat(result, "--> ");
            strcat(result, nm.files[i].filename);
            strcat(result, "\n");
            found = 1;
        }
    }

    if(!found) {
        sprintf(result, "--> No files found in folder '%s'\n", folder_path);
    }

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, result);
    send_complete_message(client_sock, &response);

    pthread_mutex_unlock(&nm.lock);
}

// Async replication function (non-blocking)
void* replicate_file_async(void *arg) {
    struct {
        char filename[MAX_FILENAME];
        int primary_ss_idx;
        int replica_ss_idx;
        char folder_path[MAX_PATH_LENGTH];
    } *repl_args = (typeof(repl_args))arg;

    // Read file from primary SS
    int primary_sock = socket(AF_INET, SOCK_STREAM, 0);
    set_socket_timeout(primary_sock, 10); // 10 second timeout
    struct sockaddr_in primary_addr;
    primary_addr.sin_family = AF_INET;
    primary_addr.sin_port = htons(nm.storage_servers[repl_args->primary_ss_idx].client_port);
    inet_pton(AF_INET, nm.storage_servers[repl_args->primary_ss_idx].ip, &primary_addr.sin_addr);

    if(connect(primary_sock, (struct sockaddr*)&primary_addr, sizeof(primary_addr)) == 0) {
        Message read_msg;
        read_msg.operation = OP_READ;
        strcpy(read_msg.filename, repl_args->filename);
        if(repl_args->folder_path[0] != '\0') {
            strcpy(read_msg.data, repl_args->folder_path);
        }

        send_complete_message(primary_sock, &read_msg);
        Message read_response;
        recv_complete_message(primary_sock, &read_response);
        close(primary_sock);

        if(read_response.error_code == ERR_SUCCESS) {
            // Write to replica SS
            int replica_sock = socket(AF_INET, SOCK_STREAM, 0);
            set_socket_timeout(replica_sock, 10); // 10 second timeout
            struct sockaddr_in replica_addr;
            replica_addr.sin_family = AF_INET;
            replica_addr.sin_port = htons(nm.storage_servers[repl_args->replica_ss_idx].client_port);
            inet_pton(AF_INET, nm.storage_servers[repl_args->replica_ss_idx].ip, &replica_addr.sin_addr);

            if(connect(replica_sock, (struct sockaddr*)&replica_addr, sizeof(replica_addr)) == 0) {
                Message sync_msg;
                sync_msg.operation = OP_SYNC_FILE;
                strcpy(sync_msg.filename, repl_args->filename);
                strcpy(sync_msg.data, read_response.data); // File content
                if(repl_args->folder_path[0] != '\0') {
                    // Include folder path somehow - use a special format
                    char sync_data[MAX_BUFFER_SIZE];
                    sprintf(sync_data, "FOLDER|%s|CONTENT|%s", repl_args->folder_path, read_response.data);
                    strncpy(sync_msg.data, sync_data, MAX_BUFFER_SIZE - 1);
                }

                send_complete_message(replica_sock, &sync_msg);
                Message sync_response;
                recv_complete_message(replica_sock, &sync_response);
                close(replica_sock);

                if(sync_response.error_code == ERR_SUCCESS) {
                    log_message("NM", "File replicated: %s from SS%d to SS%d",
                                repl_args->filename, repl_args->primary_ss_idx, repl_args->replica_ss_idx);
                } else {
                    log_message("NM", "Replication failed: %s to SS%d",
                                repl_args->filename, repl_args->replica_ss_idx);
                }
            }
        }
    }

    free(repl_args);
    return NULL;
}

void handle_heartbeat(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    // Find SS by IP/port
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    getpeername(client_sock, (struct sockaddr*)&addr, &addr_len);
    char ss_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr.sin_addr, ss_ip, INET_ADDRSTRLEN);
    int ss_port = ntohs(addr.sin_port);

    // Find matching SS
    for(int i = 0; i < nm.ss_count; i++) {
        if(strcmp(nm.storage_servers[i].ip, ss_ip) == 0 &&
           nm.storage_servers[i].nm_port == ss_port) {
            nm.storage_servers[i].last_heartbeat = time(NULL);
            if(!nm.storage_servers[i].is_active) {
                nm.storage_servers[i].is_active = 1;
                log_message("NM", "Storage Server %d (%s:%d) recovered", i, ss_ip, ss_port);
            }
            break;
        }
    }

    Message response;
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    send_complete_message(client_sock, &response);

    pthread_mutex_unlock(&nm.lock);
}

// Background thread to monitor SS health
void* monitor_ss_health(void *arg) {
    while(1) {
        sleep(5); // Check every 5 seconds

        pthread_mutex_lock(&nm.lock);
        time_t now = time(NULL);
        for(int i = 0; i < nm.ss_count; i++) {
            if(nm.storage_servers[i].is_active) {
                // If no heartbeat for 15 seconds, mark as down
                if(now - nm.storage_servers[i].last_heartbeat > 15) {
                    nm.storage_servers[i].is_active = 0;
                    log_message("NM", "Storage Server %d (%s:%d) marked as DOWN (no heartbeat for %ld seconds)",
                                i, nm.storage_servers[i].ip, nm.storage_servers[i].nm_port,
                                now - nm.storage_servers[i].last_heartbeat);
                }
            }
        }
        pthread_mutex_unlock(&nm.lock);
    }
    return NULL;
}

void update_file_size(const char *filename) {
    int idx = trie_search(nm.file_trie, filename);
    if(idx == -1) return;

    int ss_idx = nm.files[idx].ss_index;
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    set_socket_timeout(ss_sock, 10); // 10 second timeout
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        Message size_msg;
        size_msg.operation = OP_INFO;
        strcpy(size_msg.filename, filename);
        strcpy(size_msg.data, "GET_SIZE");

        send_complete_message(ss_sock, &size_msg);
        Message response;
        recv_complete_message(ss_sock, &response);

        if(response.error_code == ERR_SUCCESS) {
            long size;
            if(sscanf(response.data, "%ld", &size) == 1) {
                nm.files[idx].size = size;
                save_metadata();
            }
        }
        close(ss_sock);
    }
}

// Helper function to trim whitespace from start and end of string
static void trim_whitespace(char *str) {
    if(!str || strlen(str) == 0) return;

    // Trim leading whitespace
    int start = 0;
    while(str[start] == ' ' || str[start] == '\t' || str[start] == '\n' || str[start] == '\r') {
        start++;
    }

    if(start > 0) {
        memmove(str, str + start, strlen(str) - start + 1);
    }

    // Trim trailing whitespace
    int len = strlen(str);
    while(len > 0 && (str[len-1] == ' ' || str[len-1] == '\t' || str[len-1] == '\n' || str[len-1] == '\r')) {
        len--;
    }
    str[len] = '\0';
}

// Split content into sentences (matching storage_server.c implementation)
static void split_into_sentences(const char *content, char sentences[][MAX_SENTENCE_LENGTH], int *count) {
    *count = 0;
    int sent_idx = 0;
    int char_idx = 0;

    for(int i = 0; content[i] != '\0'; i++) {
        // Don't include the delimiter in the sentence - it marks the end
        if(content[i] == '.' || content[i] == '!' || content[i] == '?') {
            sentences[sent_idx][char_idx] = '\0';
            // Trim whitespace from the sentence
            trim_whitespace(sentences[sent_idx]);
            sent_idx++;
            char_idx = 0;

            if(sent_idx >= MAX_FILES) break;
        } else {
            sentences[sent_idx][char_idx++] = content[i];
        }
    }

    if(char_idx > 0 && sent_idx < MAX_FILES) {
        sentences[sent_idx][char_idx] = '\0';
        // Trim whitespace from the last sentence
        trim_whitespace(sentences[sent_idx]);
        sent_idx++;
    }

    *count = sent_idx;
}

// Format file content for shell execution: split sentences and join with newlines
static int format_file_for_execution(const char *file_content, char *formatted_output, size_t output_size) {
    // Dynamically allocate sentences array to avoid stack overflow
    char (*sentences)[MAX_SENTENCE_LENGTH] = malloc(MAX_FILES * MAX_SENTENCE_LENGTH);
    if(!sentences) {
        log_message("NM", "Failed to allocate memory for sentences array");
        formatted_output[0] = '\0';
        return 0;
    }

    int sentence_count;
    split_into_sentences(file_content, sentences, &sentence_count);

    formatted_output[0] = '\0';
    size_t current_len = 0;

    for(int i = 0; i < sentence_count; i++) {
        size_t sentence_len = strlen(sentences[i]);

        // Check if adding this sentence would overflow
        if(current_len + sentence_len + 2 > output_size) {
            log_message("NM", "Warning: Formatted content exceeds buffer size, truncating");
            break;
        }

        // Add sentence followed by newline
        if(i > 0) {
            strcat(formatted_output, "\n");
            current_len++;
        }
        strcat(formatted_output, sentences[i]);
        current_len += sentence_len;
    }

    free(sentences);
    return sentence_count;
}

// Stream command output line-by-line to client
static int stream_command_output(FILE *cmd_fp, int client_sock) {
    char line[512];
    int line_count = 0;
    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    response.operation = OP_ACK;

    // Stream output line by line
    while(fgets(line, sizeof(line), cmd_fp) != NULL) {
        line_count++;

        // Send line as output chunk
        // Use error_code = ERR_SUCCESS to indicate more data coming
        response.error_code = ERR_SUCCESS;
        strncpy(response.data, line, MAX_BUFFER_SIZE - 1);
        response.data[MAX_BUFFER_SIZE - 1] = '\0';

        if(send_complete_message(client_sock, &response) < 0) {
            log_message("NM", "Failed to send output line to client");
            return -1;
        }
    }

    return line_count;
}

void handle_exec(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    // Find the file
    int idx = trie_search(nm.file_trie, msg->filename);

    Message response;
    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Check permission
    if(!check_permission(msg->filename, msg->username, ACCESS_READ)) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Permission denied");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Fetch file content directly from SS
    int ss_idx = nm.files[idx].ss_index;
    if(ss_idx < 0 || ss_idx >= nm.ss_count) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Invalid storage server index");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    StorageServerInfo *ss = &nm.storage_servers[ss_idx];

    // Connect to SS
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    if(ss_sock < 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to create socket");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss->client_port);
    inet_pton(AF_INET, ss->ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) < 0) {
        close(ss_sock);
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to connect to Storage Server");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Request file content from SS
    Message ss_msg;
    ss_msg.operation = OP_EXEC;
    strcpy(ss_msg.filename, msg->filename);
    strcpy(ss_msg.username, msg->username);

    if(send_complete_message(ss_sock, &ss_msg) < 0) {
        close(ss_sock);
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to send request to Storage Server");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    Message ss_response;
    int recv_bytes = recv_complete_message(ss_sock, &ss_response);
    close(ss_sock);

    if(recv_bytes <= 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to receive response from Storage Server");
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    if(ss_response.error_code != ERR_SUCCESS) {
        response.operation = OP_ERROR;
        response.error_code = ss_response.error_code;
        strncpy(response.data, ss_response.data, MAX_BUFFER_SIZE - 1);
        response.data[MAX_BUFFER_SIZE - 1] = '\0';
        send_complete_message(client_sock, &response);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    pthread_mutex_unlock(&nm.lock);

    // Format file content for execution (split sentences, join with newlines)
    char formatted_content[MAX_BUFFER_SIZE];
    int sentence_count = format_file_for_execution(ss_response.data, formatted_content, sizeof(formatted_content));

    if(sentence_count == 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_INVALID_OPERATION;
        strcpy(response.data, "File is empty or contains no valid sentences");
        if(send_complete_message(client_sock, &response) < 0) {
            log_message("NM", "Failed to send error response for empty file");
        }
        return;
    }

    // Create temporary script file
    char temp_file[128];
    sprintf(temp_file, "/tmp/nfs_exec_%ld_%d.sh", time(NULL), getpid());

    FILE *fp = fopen(temp_file, "w");
    if(!fp) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        sprintf(response.data, "Failed to create temporary file: %s", strerror(errno));
        send_complete_message(client_sock, &response);
        return;
    }

    // Write formatted content to temp file
    if(fprintf(fp, "%s\n", formatted_content) < 0) {
        fclose(fp);
        remove(temp_file);
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to write to temporary file");
        send_complete_message(client_sock, &response);
        return;
    }
    fclose(fp);

    // Execute the script and stream output
    char exec_cmd[MAX_PATH_LENGTH];
    sprintf(exec_cmd, "bash %s 2>&1", temp_file);

    fp = popen(exec_cmd, "r");
    if(!fp) {
        remove(temp_file);
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        sprintf(response.data, "Failed to execute command: %s", strerror(errno));
        send_complete_message(client_sock, &response);
        return;
    }

    // Stream output line by line to client
    log_message("NM", "Starting to stream command output for %s", msg->filename);
    int lines_sent = stream_command_output(fp, client_sock);
    log_message("NM", "Finished streaming: %d lines sent", lines_sent);

    int exit_status = pclose(fp);
    log_message("NM", "Command process closed with exit status %d", exit_status);

    // Clean up temp file
    remove(temp_file);

    // Always send final completion message, even if no output was produced
    response.operation = OP_ACK;
    if(lines_sent < 0) {
        // Error occurred during streaming
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "EXEC_COMPLETE: Error occurred while streaming output");
    } else if(exit_status == -1) {
        // pclose() failed
        response.error_code = ERR_SERVER_ERROR;
        sprintf(response.data, "EXEC_COMPLETE: Failed to close command process (%d lines sent)", lines_sent);
    } else if(exit_status != 0) {
        // Command failed - send error indication
        response.error_code = ERR_SERVER_ERROR;
        sprintf(response.data, "EXEC_COMPLETE: Command exited with status %d (%d lines sent)", exit_status, lines_sent);
    } else {
        // Command succeeded
        response.error_code = ERR_SUCCESS;
        sprintf(response.data, "EXEC_COMPLETE: Command executed successfully (%d lines sent)", lines_sent);
    }

    // Send final completion message - critical that this always happens
    ssize_t sent_bytes = send_complete_message(client_sock, &response);
    if(sent_bytes < 0) {
        log_message("NM", "Failed to send EXEC completion message to client: %s", strerror(errno));
    } else if(sent_bytes != sizeof(Message)) {
        log_message("NM", "Partial send of EXEC completion message: %zd/%zu bytes", sent_bytes, sizeof(Message));
    } else {
        log_message("NM", "Sent EXEC completion message successfully");
    }

    log_message("NM", "Executed file %s for %s (%d lines, exit status %d)",
                msg->filename, msg->username, lines_sent, exit_status);
}

void* handle_client(void *arg) {
    int client_sock = *(int*)arg;
    free(arg);

    // Get client connection info for logging
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    getpeername(client_sock, (struct sockaddr*)&addr, &addr_len);
    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr.sin_addr, client_ip, sizeof(client_ip));
    int client_port = ntohs(addr.sin_port);

    Message msg;

    while(recv_complete_message(client_sock, &msg) > 0) {
        log_message("NM", "Request from %s (%s:%d): operation=%d, file=%s",
                    msg.username, client_ip, client_port, msg.operation, msg.filename);

        switch(msg.operation) {
            case OP_REGISTER_CLIENT:
                handle_register_client(client_sock, &msg);
                break;
            case OP_REGISTER_SS:
                handle_register_ss(client_sock, &msg);
                break;
            case OP_VIEW:
                handle_view(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): VIEW completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_CREATE:
                handle_create(client_sock, &msg);
                break;
            case OP_INFO:
                // Update file size before showing info
                pthread_mutex_lock(&nm.lock);
                update_file_size(msg.filename);
                pthread_mutex_unlock(&nm.lock);
                handle_info(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): INFO for %s completed",
                            msg.username, client_ip, client_port, msg.filename);
                break;
            case OP_ADD_ACCESS:
                handle_add_access(client_sock, &msg);
                break;
            case OP_REM_ACCESS:
                handle_rem_access(client_sock, &msg);
                break;
            case OP_LIST_USERS:
                handle_list_users(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): LIST completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_REQUEST_ACCESS:
                handle_request_access(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): REQUEST_ACCESS completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_LIST_REQUESTS:
                handle_list_requests(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): LIST_REQUESTS completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_APPROVE_REQUEST:
                handle_approve_request(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): APPROVE_REQUEST completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_REJECT_REQUEST:
                handle_reject_request(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): REJECT_REQUEST completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_CHECKPOINT:
                handle_checkpoint(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): CHECKPOINT completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_VIEWCHECKPOINT:
                handle_view_checkpoint(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): VIEWCHECKPOINT completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_REVERT:
                handle_revert(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): REVERT completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_LISTCHECKPOINTS:
                handle_list_checkpoints(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): LISTCHECKPOINTS completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_CREATEFOLDER:
                handle_create_folder(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): CREATEFOLDER completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_MOVE:
                handle_move(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): MOVE completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_VIEWFOLDER:
                handle_view_folder(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): VIEWFOLDER completed",
                            msg.username, client_ip, client_port);
                break;
            case OP_HEARTBEAT:
                handle_heartbeat(client_sock, &msg);
                break;
            case OP_GET_EDITORS:
                // Forward to storage server
                {
                    int idx = trie_search(nm.file_trie, msg.filename);
                    if(idx != -1) {
                        int ss_idx = nm.files[idx].ss_index;
                        if(!nm.storage_servers[ss_idx].is_active &&
                           nm.files[idx].replica_ss_index >= 0 &&
                           nm.files[idx].replica_ss_index < nm.ss_count &&
                           nm.storage_servers[nm.files[idx].replica_ss_index].is_active) {
                            ss_idx = nm.files[idx].replica_ss_index;
                        }

                        int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
                        set_socket_timeout(ss_sock, 10); // 10 second timeout
                        struct sockaddr_in ss_addr;
                        ss_addr.sin_family = AF_INET;
                        ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
                        inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

                        if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
                            send_complete_message(ss_sock, &msg);
                            Message ss_response;
                            recv_complete_message(ss_sock, &ss_response);
                            send_complete_message(client_sock, &ss_response);
                            close(ss_sock);
                        }
                    }
                }
                break;
            case OP_DELETE:
                handle_delete(client_sock, &msg);
                break;
            case OP_EXEC:
                // NM fetches file and executes directly
                handle_exec(client_sock, &msg);
                log_message("NM", "Response to %s (%s:%d): EXEC %s completed",
                            msg.username, client_ip, client_port, msg.filename);
                break;
            case OP_READ:
            case OP_STREAM:
            {
                // These operations require SS info but don't update file size
                pthread_mutex_lock(&nm.lock);

                // Parse folder path from filename if present (e.g., "folder/file.txt" or "folder/subfolder/file.txt")
                char actual_filename[MAX_FILENAME];
                char folder_path_from_filename[MAX_PATH_LENGTH] = "";
                char *slash_pos = strrchr(msg.filename, '/'); // Use LAST slash for nested paths
                if(slash_pos) {
                    int folder_len = slash_pos - msg.filename;
                    strncpy(folder_path_from_filename, msg.filename, folder_len);
                    folder_path_from_filename[folder_len] = '\0';
                    strcpy(actual_filename, slash_pos + 1);
                } else {
                    strcpy(actual_filename, msg.filename);
                }

                int idx = trie_search(nm.file_trie, actual_filename);

                Message response;
                if(idx == -1) {
                    response.operation = OP_ERROR;
                    response.error_code = ERR_FILE_NOT_FOUND;
                    send_complete_message(client_sock, &response);
                    log_message("NM", "Response to %s (%s:%d): %s failed - file not found",
                                msg.username, client_ip, client_port,
                                msg.operation == OP_READ ? "READ" : "STREAM");
                } else {
                    // Verify folder path matches if folder was specified in filename
                    if(folder_path_from_filename[0] != '\0' &&
                       strcmp(nm.files[idx].folder_path, folder_path_from_filename) != 0) {
                        response.operation = OP_ERROR;
                        response.error_code = ERR_FILE_NOT_FOUND;
                        send_complete_message(client_sock, &response);
                        pthread_mutex_unlock(&nm.lock);
                        break;
                    }

                    // Check permissions (use actual filename)
                    if(!check_permission(actual_filename, msg.username, ACCESS_READ)) {
                        response.operation = OP_ERROR;
                        response.error_code = ERR_PERMISSION_DENIED;
                        send_complete_message(client_sock, &response);
                        log_message("NM", "Response to %s (%s:%d): %s failed - permission denied",
                                    msg.username, client_ip, client_port,
                                    msg.operation == OP_READ ? "READ" : "STREAM");
                    } else {
                        // Update file size before read (use actual filename)
                        update_file_size(actual_filename);

                        // Send SS info to client (include folder path if present)
                        StorageServerInfo *ss = &nm.storage_servers[nm.files[idx].ss_index];
                        
                        // Verify SS index is valid
                        if(nm.files[idx].ss_index < 0 || nm.files[idx].ss_index >= nm.ss_count) {
                            log_message("NM", "ERROR: Invalid SS index %d for file %s (ss_count=%d)", 
                                       nm.files[idx].ss_index, msg.filename, nm.ss_count);
                            response.operation = OP_ERROR;
                            response.error_code = ERR_SERVER_ERROR;
                            strcpy(response.data, "Invalid storage server index");
                            send_complete_message(client_sock, &response);
                            pthread_mutex_unlock(&nm.lock);
                            break;
                        }
                        
                        response.operation = OP_ACK;
                        response.error_code = ERR_SUCCESS;
                        if(nm.files[idx].folder_path[0] != '\0') {
                            sprintf(response.data, "%s %d %s", ss->ip, ss->client_port, nm.files[idx].folder_path);
                        } else {
                            sprintf(response.data, "%s %d", ss->ip, ss->client_port);
                        }
                        
                        log_message("NM", "Sending SS info to client for %s: IP=%s, port=%d (ss_idx=%d)",
                                   msg.filename, ss->ip, ss->client_port, nm.files[idx].ss_index);
                        send_complete_message(client_sock, &response);

                        // Update last accessed
                        nm.files[idx].last_accessed = time(NULL);
                        strcpy(nm.files[idx].last_accessed_by, msg.username);
                        save_metadata();

                        log_message("NM", "Response to %s (%s:%d): Redirected to SS%d (%s:%d) for %s",
                                    msg.username, client_ip, client_port, nm.files[idx].ss_index,
                                    ss->ip, ss->client_port, msg.operation == OP_READ ? "READ" : "STREAM");
                    }
                }
                pthread_mutex_unlock(&nm.lock);
                break;
            }
            case OP_WRITE:
            case OP_UNDO:
            {
                // These operations require SS info and update metadata
                pthread_mutex_lock(&nm.lock);

                // Parse folder path from filename if present (e.g., "folder/file.txt" or "folder/subfolder/file.txt")
                char actual_filename[MAX_FILENAME];
                char folder_path_from_filename[MAX_PATH_LENGTH] = "";
                char *slash_pos = strrchr(msg.filename, '/'); // Use LAST slash for nested paths
                if(slash_pos) {
                    int folder_len = slash_pos - msg.filename;
                    strncpy(folder_path_from_filename, msg.filename, folder_len);
                    folder_path_from_filename[folder_len] = '\0';
                    strcpy(actual_filename, slash_pos + 1);
                } else {
                    strcpy(actual_filename, msg.filename);
                }

                int idx = trie_search(nm.file_trie, actual_filename);

                Message response;
                if(idx == -1) {
                    response.operation = OP_ERROR;
                    response.error_code = ERR_FILE_NOT_FOUND;
                    send_complete_message(client_sock, &response);
                    log_message("NM", "Response to %s (%s:%d): %s failed - file not found",
                                msg.username, client_ip, client_port,
                                msg.operation == OP_WRITE ? "WRITE" : "UNDO");
                    pthread_mutex_unlock(&nm.lock);
                } else {
                    // Verify folder path matches if folder was specified in filename
                    if(folder_path_from_filename[0] != '\0' &&
                       strcmp(nm.files[idx].folder_path, folder_path_from_filename) != 0) {
                        response.operation = OP_ERROR;
                        response.error_code = ERR_FILE_NOT_FOUND;
                        send_complete_message(client_sock, &response);
                        pthread_mutex_unlock(&nm.lock);
                        break;
                    }

                    // Check permissions (use actual filename)
                    if(!check_permission(actual_filename, msg.username, ACCESS_WRITE)) {
                        response.operation = OP_ERROR;
                        response.error_code = ERR_PERMISSION_DENIED;
                        send_complete_message(client_sock, &response);
                        log_message("NM", "Response to %s (%s:%d): %s failed - permission denied",
                                    msg.username, client_ip, client_port,
                                    msg.operation == OP_WRITE ? "WRITE" : "UNDO");
                        pthread_mutex_unlock(&nm.lock);
                    } else {
                        // Send SS info to client (use replica if primary is down)
                        int ss_idx = nm.files[idx].ss_index;
                        if(!nm.storage_servers[ss_idx].is_active &&
                           nm.files[idx].replica_ss_index >= 0 &&
                           nm.files[idx].replica_ss_index < nm.ss_count &&
                           nm.storage_servers[nm.files[idx].replica_ss_index].is_active) {
                            ss_idx = nm.files[idx].replica_ss_index;
                            log_message("NM", "Using replica SS%d for file %s (primary SS%d is down)",
                                        ss_idx, msg.filename, nm.files[idx].ss_index);
                        }

                        StorageServerInfo *ss = &nm.storage_servers[ss_idx];
                        // Verify SS index is valid
                        if(ss_idx < 0 || ss_idx >= nm.ss_count) {
                            log_message("NM", "ERROR: Invalid SS index %d for file %s (ss_count=%d)", ss_idx, msg.filename, nm.ss_count);
                            response.operation = OP_ERROR;
                            response.error_code = ERR_SERVER_ERROR;
                            strcpy(response.data, "Invalid storage server index");
                            send_complete_message(client_sock, &response);
                            pthread_mutex_unlock(&nm.lock);
                            break;
                        }
                        response.operation = OP_ACK;
                        response.error_code = ERR_SUCCESS;
                        if(nm.files[idx].folder_path[0] != '\0') {
                            sprintf(response.data, "%s %d %s", ss->ip, ss->client_port, nm.files[idx].folder_path);
                        } else {
                            sprintf(response.data, "%s %d", ss->ip, ss->client_port);
                        }
                        log_message("NM", "Sending SS info to client for %s: IP=%s, port=%d (ss_idx=%d, stored_ss_count=%d)", 
                                   msg.filename, ss->ip, ss->client_port, ss_idx, nm.ss_count);
                        send_complete_message(client_sock, &response);

                        // Update metadata immediately
                        nm.files[idx].last_accessed = time(NULL);
                        nm.files[idx].last_modified = nm.files[idx].last_accessed;
                        strcpy(nm.files[idx].last_accessed_by, msg.username);
                        save_metadata();

                        // Trigger async replication if replica exists
                        if(msg.operation == OP_WRITE && nm.files[idx].replica_ss_index >= 0 &&
                           nm.files[idx].replica_ss_index < nm.ss_count &&
                           nm.storage_servers[nm.files[idx].replica_ss_index].is_active) {
                            struct {
                                char filename[MAX_FILENAME];
                                int primary_ss_idx;
                                int replica_ss_idx;
                                char folder_path[MAX_PATH_LENGTH];
                            } *repl_args = malloc(sizeof(*repl_args));
                            strcpy(repl_args->filename, msg.filename);
                            repl_args->primary_ss_idx = nm.files[idx].ss_index;
                            repl_args->replica_ss_idx = nm.files[idx].replica_ss_index;
                            strcpy(repl_args->folder_path, nm.files[idx].folder_path);

                            pthread_t repl_thread;
                            pthread_create(&repl_thread, NULL, replicate_file_async, repl_args);
                            pthread_detach(repl_thread);
                        }

                        log_message("NM", "Response to %s (%s:%d): Redirected to SS%d (%s:%d) for %s",
                                    msg.username, client_ip, client_port, nm.files[idx].ss_index,
                                    ss->ip, ss->client_port, msg.operation == OP_WRITE ? "WRITE" : "UNDO");

                        pthread_mutex_unlock(&nm.lock);
                    }
                }
                break;
            }
        }
    }

    log_message("NM", "Client disconnected: %s:%d", client_ip, client_port);
    close(client_sock);
    return NULL;
}

int main() {
    printf("Starting Name Server on port %d...\n", NM_PORT);

    init_logging("NM");
    init_name_server();

    int server_sock = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in server_addr;
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;  // Already listening on all interfaces - GOOD!
    server_addr.sin_port = htons(NM_PORT);

    bind(server_sock, (struct sockaddr*)&server_addr, sizeof(server_addr));
    listen(server_sock, 50);

    log_message("NM", "Name Server started successfully on 0.0.0.0:%d", NM_PORT);

    // Start background thread for SS health monitoring
    pthread_t monitor_thread;
    pthread_create(&monitor_thread, NULL, monitor_ss_health, NULL);
    pthread_detach(monitor_thread);

    while(1) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        int *client_sock = malloc(sizeof(int));
        *client_sock = accept(server_sock, (struct sockaddr*)&client_addr, &addr_len);

        pthread_t thread;
        pthread_create(&thread, NULL, handle_client, client_sock);
        pthread_detach(thread);
    }

    close(server_sock);
    return 0;
}
