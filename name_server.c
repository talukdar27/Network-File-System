#include "common.h"
#include <signal.h>

#define NM_PORT 8080
#define METADATA_FILE "nm_metadata.dat"
#define CLIENTS_FILE "nm_clients.dat"  // Add this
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

void init_name_server() {
    nm.file_count = 0;
    nm.ss_count = 0;
    nm.client_count = 0;
    nm.cache_count = 0;
    nm.file_trie = create_trie_node();
    pthread_mutex_init(&nm.lock, NULL);

    // Load metadata from file if exists
    FILE *fp = fopen(METADATA_FILE, "rb");
    if(fp) {
        fread(&nm.file_count, sizeof(int), 1, fp);
        fread(nm.files, sizeof(FileMetadata), nm.file_count, fp);
        fclose(fp);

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
    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr.sin_addr, client_ip, sizeof(client_ip));
    int client_port = ntohs(addr.sin_port);

    StorageServerInfo *ss = &nm.storage_servers[nm.ss_count];
    sscanf(msg->data, "%s %d %d", ss->ip, &ss->nm_port, &ss->client_port);
    ss->is_active = 1;
    ss->num_paths = 0;

    log_message("NM", "Storage Server registered: %s:%d (connected from %s:%d, client_port: %d)",
                ss->ip, ss->nm_port, client_ip, client_port, ss->client_port);

    Message response;
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    sprintf(response.data, "%d", nm.ss_count);
    send(client_sock, &response, sizeof(Message), 0);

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
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Maximum clients limit reached");
            send(client_sock, &response, sizeof(Message), 0);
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
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    send(client_sock, &response, sizeof(Message), 0);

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
            send(client_sock, &response, sizeof(Message), 0);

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
        send(client_sock, &response, sizeof(Message), 0);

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
        send(client_sock, &response, sizeof(Message), 0);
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
        send(client_sock, &response, sizeof(Message), 0);
        log_message("NM", "CREATE failed: no storage servers - %s by %s (%s:%d)",
                    msg->filename, msg->username, client_ip, client_port);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    int ss_idx = nm.file_count % nm.ss_count;

    // Create file metadata
    FileMetadata *file = &nm.files[nm.file_count];
    strcpy(file->filename, msg->filename);
    strcpy(file->owner, msg->username);
    file->created = time(NULL);
    file->last_modified = file->created;
    file->last_accessed = file->created;
    strcpy(file->last_accessed_by, msg->username);
    file->size = 0;
    file->access_count = 0;
    file->ss_index = ss_idx;

    trie_insert(nm.file_trie, msg->filename, nm.file_count);
    ss_add_file(ss_idx, msg->filename);
    nm.file_count++;

    save_metadata();

    // Forward to storage server
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].nm_port);
    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        send(ss_sock, msg, sizeof(Message), 0);
        recv(ss_sock, &response, sizeof(Message), 0);
        close(ss_sock);
    }

    send(client_sock, &response, sizeof(Message), 0);

    log_message("NM", "File created: %s by %s (%s:%d) on SS%d (%s:%d)",
                msg->filename, msg->username, client_ip, client_port,
                ss_idx, nm.storage_servers[ss_idx].ip, nm.storage_servers[ss_idx].client_port);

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
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send(client_sock, &response, sizeof(Message), 0);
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
        send(client_sock, &response, sizeof(Message), 0);
        log_message("NM", "DELETE failed: permission denied - %s by %s (%s:%d)",
                    msg->filename, msg->username, client_ip, client_port);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    int ss_idx = file->ss_index;
    char filename_copy[MAX_FILENAME];
    strcpy(filename_copy, msg->filename);

    // Forward delete to storage server
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        send(ss_sock, msg, sizeof(Message), 0);
        Message ss_response;
        recv(ss_sock, &ss_response, sizeof(Message), 0);
        close(ss_sock);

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
                        ss_idx, nm.storage_servers[ss_idx].ip, nm.storage_servers[ss_idx].client_port);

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

    send(client_sock, &response, sizeof(Message), 0);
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

    for(int i = 0; i < nm.file_count; i++) {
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
                    struct sockaddr_in ss_addr;
                    ss_addr.sin_family = AF_INET;
                    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
                    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

                    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
                        Message count_msg;
                        count_msg.operation = OP_INFO;
                        strcpy(count_msg.filename, nm.files[i].filename);
                        strcpy(count_msg.data, "GET_WORD_COUNT");

                        send(ss_sock, &count_msg, sizeof(Message), 0);
                        Message count_response;
                        recv(ss_sock, &count_response, sizeof(Message), 0);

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

    if(show_details) {
        strcat(result, "---------------------------------------------------------\n");
    }

    Message response;
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strncpy(response.data, result, MAX_BUFFER_SIZE - 1);
    send(client_sock, &response, sizeof(Message), 0);

    pthread_mutex_unlock(&nm.lock);
}

void handle_info(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        send(client_sock, &response, sizeof(Message), 0);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    if(!check_permission(msg->filename, msg->username, ACCESS_READ)) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        send(client_sock, &response, sizeof(Message), 0);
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
    send(client_sock, &response, sizeof(Message), 0);

    pthread_mutex_unlock(&nm.lock);
}

void handle_add_access(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        send(client_sock, &response, sizeof(Message), 0);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    if(strcmp(file->owner, msg->username) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        send(client_sock, &response, sizeof(Message), 0);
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
    send(client_sock, &response, sizeof(Message), 0);

    log_message("NM", "Access granted: %s can %s %s",
                target_user,
                permission == ACCESS_WRITE ? "write to" : "read",
                msg->filename);

    pthread_mutex_unlock(&nm.lock);
}

void handle_rem_access(int client_sock, Message *msg) {
    pthread_mutex_lock(&nm.lock);

    Message response;
    int idx = trie_search(nm.file_trie, msg->filename);

    if(idx == -1) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        send(client_sock, &response, sizeof(Message), 0);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    FileMetadata *file = &nm.files[idx];

    if(strcmp(file->owner, msg->username) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        send(client_sock, &response, sizeof(Message), 0);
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
    send(client_sock, &response, sizeof(Message), 0);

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
    send(client_sock, &response, sizeof(Message), 0);

    pthread_mutex_unlock(&nm.lock);
}

void update_file_size(const char *filename) {
    int idx = trie_search(nm.file_trie, filename);
    if(idx == -1) return;

    int ss_idx = nm.files[idx].ss_index;
    int ss_sock = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(nm.storage_servers[ss_idx].client_port);
    inet_pton(AF_INET, nm.storage_servers[ss_idx].ip, &ss_addr.sin_addr);

    if(connect(ss_sock, (struct sockaddr*)&ss_addr, sizeof(ss_addr)) == 0) {
        Message size_msg;
        size_msg.operation = OP_INFO;
        strcpy(size_msg.filename, filename);
        strcpy(size_msg.data, "GET_SIZE");

        send(ss_sock, &size_msg, sizeof(Message), 0);
        Message response;
        recv(ss_sock, &response, sizeof(Message), 0);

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

    response.operation = OP_ACK;

    // Stream output line by line
    while(fgets(line, sizeof(line), cmd_fp) != NULL) {
        line_count++;

        // Send line as output chunk
        // Use error_code = ERR_SUCCESS to indicate more data coming
        response.error_code = ERR_SUCCESS;
        strncpy(response.data, line, MAX_BUFFER_SIZE - 1);
        response.data[MAX_BUFFER_SIZE - 1] = '\0';

        if(send(client_sock, &response, sizeof(Message), 0) < 0) {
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
        send(client_sock, &response, sizeof(Message), 0);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Check permission
    if(!check_permission(msg->filename, msg->username, ACCESS_READ)) {
        response.operation = OP_ERROR;
        response.error_code = ERR_PERMISSION_DENIED;
        strcpy(response.data, "Permission denied");
        send(client_sock, &response, sizeof(Message), 0);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Fetch file content directly from SS
    int ss_idx = nm.files[idx].ss_index;
    if(ss_idx < 0 || ss_idx >= nm.ss_count) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Invalid storage server index");
        send(client_sock, &response, sizeof(Message), 0);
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
        send(client_sock, &response, sizeof(Message), 0);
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
        send(client_sock, &response, sizeof(Message), 0);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    // Request file content from SS
    Message ss_msg;
    ss_msg.operation = OP_EXEC;
    strcpy(ss_msg.filename, msg->filename);
    strcpy(ss_msg.username, msg->username);

    if(send(ss_sock, &ss_msg, sizeof(Message), 0) < 0) {
        close(ss_sock);
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to send request to Storage Server");
        send(client_sock, &response, sizeof(Message), 0);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    Message ss_response;
    int recv_bytes = recv(ss_sock, &ss_response, sizeof(Message), 0);
    close(ss_sock);

    if(recv_bytes <= 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to receive response from Storage Server");
        send(client_sock, &response, sizeof(Message), 0);
        pthread_mutex_unlock(&nm.lock);
        return;
    }

    if(ss_response.error_code != ERR_SUCCESS) {
        response.operation = OP_ERROR;
        response.error_code = ss_response.error_code;
        strncpy(response.data, ss_response.data, MAX_BUFFER_SIZE - 1);
        response.data[MAX_BUFFER_SIZE - 1] = '\0';
        send(client_sock, &response, sizeof(Message), 0);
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
        if(send(client_sock, &response, sizeof(Message), 0) < 0) {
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
        send(client_sock, &response, sizeof(Message), 0);
        return;
    }

    // Write formatted content to temp file
    if(fprintf(fp, "%s\n", formatted_content) < 0) {
        fclose(fp);
        remove(temp_file);
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to write to temporary file");
        send(client_sock, &response, sizeof(Message), 0);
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
        send(client_sock, &response, sizeof(Message), 0);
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
    ssize_t sent_bytes = send(client_sock, &response, sizeof(Message), 0);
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

    while(recv(client_sock, &msg, sizeof(Message), 0) > 0) {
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
                int idx = trie_search(nm.file_trie, msg.filename);

                Message response;
                if(idx == -1) {
                    response.operation = OP_ERROR;
                    response.error_code = ERR_FILE_NOT_FOUND;
                    send(client_sock, &response, sizeof(Message), 0);
                    log_message("NM", "Response to %s (%s:%d): %s failed - file not found",
                                msg.username, client_ip, client_port,
                                msg.operation == OP_READ ? "READ" : "STREAM");
                } else {
                    // Check permissions
                    if(!check_permission(msg.filename, msg.username, ACCESS_READ)) {
                        response.operation = OP_ERROR;
                        response.error_code = ERR_PERMISSION_DENIED;
                        send(client_sock, &response, sizeof(Message), 0);
                        log_message("NM", "Response to %s (%s:%d): %s failed - permission denied",
                                    msg.username, client_ip, client_port,
                                    msg.operation == OP_READ ? "READ" : "STREAM");
                    } else {
                        // Update file size before read
                        update_file_size(msg.filename);

                        // Send SS info to client
                        StorageServerInfo *ss = &nm.storage_servers[nm.files[idx].ss_index];
                        response.operation = OP_ACK;
                        response.error_code = ERR_SUCCESS;
                        sprintf(response.data, "%s %d", ss->ip, ss->client_port);
                        send(client_sock, &response, sizeof(Message), 0);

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
                int idx = trie_search(nm.file_trie, msg.filename);

                Message response;
                if(idx == -1) {
                    response.operation = OP_ERROR;
                    response.error_code = ERR_FILE_NOT_FOUND;
                    send(client_sock, &response, sizeof(Message), 0);
                    log_message("NM", "Response to %s (%s:%d): %s failed - file not found",
                                msg.username, client_ip, client_port,
                                msg.operation == OP_WRITE ? "WRITE" : "UNDO");
                    pthread_mutex_unlock(&nm.lock);
                } else {
                    // Check permissions
                    if(!check_permission(msg.filename, msg.username, ACCESS_WRITE)) {
                        response.operation = OP_ERROR;
                        response.error_code = ERR_PERMISSION_DENIED;
                        send(client_sock, &response, sizeof(Message), 0);
                        log_message("NM", "Response to %s (%s:%d): %s failed - permission denied",
                                    msg.username, client_ip, client_port,
                                    msg.operation == OP_WRITE ? "WRITE" : "UNDO");
                        pthread_mutex_unlock(&nm.lock);
                    } else {
                        // Send SS info to client
                        StorageServerInfo *ss = &nm.storage_servers[nm.files[idx].ss_index];
                        response.operation = OP_ACK;
                        response.error_code = ERR_SUCCESS;
                        sprintf(response.data, "%s %d", ss->ip, ss->client_port);
                        send(client_sock, &response, sizeof(Message), 0);

                        // Update metadata immediately
                        nm.files[idx].last_accessed = time(NULL);
                        nm.files[idx].last_modified = nm.files[idx].last_accessed;
                        strcpy(nm.files[idx].last_accessed_by, msg.username);
                        save_metadata();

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
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(NM_PORT);

    bind(server_sock, (struct sockaddr*)&server_addr, sizeof(server_addr));
    listen(server_sock, 50);

    log_message("NM", "Name Server started successfully");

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
