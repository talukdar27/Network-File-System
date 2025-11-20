#include "common.h"
#ifdef __APPLE__
#include <ifaddrs.h>
#elif __linux__
#include <ifaddrs.h>
#include <netdb.h>
#endif

#define STORAGE_DIR "./storage"
#define UNDO_SUFFIX ".undo"
#define CHECKPOINT_DIR "checkpoints"

typedef struct {
    char filename[MAX_FILENAME];
    int sentence_num;
    pthread_mutex_t lock;
    int client_sock;        // Track which client holds the lock
    time_t lock_time;       // When lock was acquired
    char editor_username[MAX_USERNAME]; // Track who is editing
} SentenceLock;

typedef struct {
    int nm_port;
    int client_port;
    char nm_ip[INET_ADDRSTRLEN];
    SentenceLock sentence_locks[MAX_FILES];
    int lock_count;
    pthread_mutex_t global_lock;
} StorageServer;

StorageServer ss;

// Lock timeout in seconds
#define LOCK_TIMEOUT 30

// Forward declarations
void* send_heartbeat(void *arg);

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

void init_storage_server(int nm_port, int client_port, const char *nm_ip) {
    ss.nm_port = nm_port;
    ss.client_port = client_port;
    strcpy(ss.nm_ip, nm_ip);
    ss.lock_count = 0;
    pthread_mutex_init(&ss.global_lock, NULL);

    // Create storage directory if not exists
    mkdir(STORAGE_DIR, 0777);

    // Create checkpoints directory if not exists
    char checkpoint_base[MAX_PATH_LENGTH];
    sprintf(checkpoint_base, "%s/%s", STORAGE_DIR, CHECKPOINT_DIR);
    mkdir(checkpoint_base, 0777);

    log_message("SS", "Storage Server initialized (NM:%d, Client:%d)",
                nm_port, client_port);

    // Start heartbeat thread
    pthread_t heartbeat_thread;
    pthread_create(&heartbeat_thread, NULL, send_heartbeat, NULL);
    pthread_detach(heartbeat_thread);
}

char* get_file_path(const char *filename, char *buffer) {
    // For backward compatibility, if no folder path is provided, use root
    sprintf(buffer, "%s/%s", STORAGE_DIR, filename);
    return buffer;
}

char* get_file_path_with_folder(const char *filename, const char *folder_path, char *buffer) {
    if(folder_path && folder_path[0] != '\0') {
        // Create folder structure if needed
        char folder_full_path[MAX_PATH_LENGTH];
        sprintf(folder_full_path, "%s/%s", STORAGE_DIR, folder_path);
        mkdir(folder_full_path, 0777);

        sprintf(buffer, "%s/%s/%s", STORAGE_DIR, folder_path, filename);
    } else {
        sprintf(buffer, "%s/%s", STORAGE_DIR, filename);
    }
    return buffer;
}

pthread_mutex_t* get_sentence_lock(const char *filename, int sentence_num, int client_sock) {
    pthread_mutex_lock(&ss.global_lock);

    // Check for existing lock
    for(int i = 0; i < ss.lock_count; i++) {
        if(strcmp(ss.sentence_locks[i].filename, filename) == 0 &&
           ss.sentence_locks[i].sentence_num == sentence_num) {

            // Check if lock has timed out
            time_t now = time(NULL);
            if(difftime(now, ss.sentence_locks[i].lock_time) > LOCK_TIMEOUT) {
                log_message("SS", "Lock timeout for %s sentence %d, releasing stale lock",
                            filename, sentence_num);
                pthread_mutex_unlock(&ss.sentence_locks[i].lock);
                ss.sentence_locks[i].client_sock = -1;
            }

            pthread_mutex_unlock(&ss.global_lock);
            return &ss.sentence_locks[i].lock;
        }
    }

    // Create new lock
    if(ss.lock_count >= MAX_FILES) {
        pthread_mutex_unlock(&ss.global_lock);
        return NULL;
    }

    SentenceLock *lock = &ss.sentence_locks[ss.lock_count++];
    strcpy(lock->filename, filename);
    lock->sentence_num = sentence_num;
    lock->client_sock = -1;
    lock->lock_time = 0;
    lock->editor_username[0] = '\0';
    pthread_mutex_init(&lock->lock, NULL);

    pthread_mutex_unlock(&ss.global_lock);
    return &lock->lock;
}

// Release all locks held by a client socket
void release_client_locks(int client_sock) {
    pthread_mutex_lock(&ss.global_lock);

    int released_count = 0;
    for(int i = 0; i < ss.lock_count; i++) {
        if(ss.sentence_locks[i].client_sock == client_sock) {
            pthread_mutex_unlock(&ss.sentence_locks[i].lock);
            ss.sentence_locks[i].client_sock = -1;
            ss.sentence_locks[i].lock_time = 0;
            released_count++;
            log_message("SS", "Released lock for %s sentence %d due to client disconnect",
                        ss.sentence_locks[i].filename, ss.sentence_locks[i].sentence_num);
        }
    }

    pthread_mutex_unlock(&ss.global_lock);

    if(released_count > 0) {
        log_message("SS", "Released %d locks for disconnected client socket %d",
                    released_count, client_sock);
    }
}

// Update lock indices when sentences are split/inserted
// This is called when sentence at 'split_sentence_num' splits into 'new_count' sentences
// Sentences after split_sentence_num need to shift forward by (new_count - 1)
void update_locks_after_split(const char *filename, int split_sentence_num, int new_count) {
    pthread_mutex_lock(&ss.global_lock);

    int shift_amount = new_count - 1; // How many positions to shift

    for(int i = 0; i < ss.lock_count; i++) {
        if(strcmp(ss.sentence_locks[i].filename, filename) == 0) {
            // If lock is on a sentence after the split point, shift it forward
            if(ss.sentence_locks[i].sentence_num > split_sentence_num) {
                int new_sentence_num = ss.sentence_locks[i].sentence_num + shift_amount;
                if(new_sentence_num < MAX_FILES) {
                    log_message("SS", "Updating lock for %s: sentence %d -> %d (split at %d)",
                                filename, ss.sentence_locks[i].sentence_num, new_sentence_num, split_sentence_num);
                    ss.sentence_locks[i].sentence_num = new_sentence_num;
                } else {
                    // Lock is now out of bounds, release it
                    log_message("SS", "Releasing lock for %s sentence %d (out of bounds after split)",
                                filename, ss.sentence_locks[i].sentence_num);
                    pthread_mutex_unlock(&ss.sentence_locks[i].lock);
                    ss.sentence_locks[i].client_sock = -1;
                    ss.sentence_locks[i].lock_time = 0;
                }
            }
        }
    }

    pthread_mutex_unlock(&ss.global_lock);
}

void handle_create(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];

    // Check if folder path is provided in msg->data
    if(msg->data[0] != '\0' && strchr(msg->data, '/') == NULL) {
        // msg->data contains folder path
        get_file_path_with_folder(msg->filename, msg->data, filepath);
    } else {
        // Backward compatible - no folder
        get_file_path(msg->filename, filepath);
    }

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    FILE *fp = fopen(filepath, "w");
    if(fp) {
        fclose(fp);
        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;
        strcpy(response.data, "File Created Successfully!");
        log_message("SS", "File created: %s", msg->filename);
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to create file");
    }

    send_complete_message(client_sock, &response);
}

void handle_read(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    // Check if folder path is provided in msg->data
    // If msg->data is empty or contains spaces, it's not a folder path
    if(msg->data[0] != '\0' && strchr(msg->data, ' ') == NULL) {
        // msg->data contains folder path
        get_file_path_with_folder(msg->filename, msg->data, filepath);
    } else {
        // Backward compatible - no folder or data contains something else
        get_file_path(msg->filename, filepath);
    }

    log_message("SS", "handle_read: filename=%s, data='%s', filepath=%s",
                msg->filename, msg->data, filepath);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    FILE *fp = fopen(filepath, "r");
    if(!fp) {
        log_message("SS", "File not found at path: %s (errno: %d)", filepath, errno);
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        return;
    }

    char content[MAX_BUFFER_SIZE] = "";
    char line[1024];
    while(fgets(line, sizeof(line), fp)) {
        strcat(content, line);
    }
    fclose(fp);

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    memset(response.data, 0, MAX_BUFFER_SIZE); // Clear first
    strncpy(response.data, content, MAX_BUFFER_SIZE - 1);
    response.data[MAX_BUFFER_SIZE - 1] = '\0'; // Ensure null termination

    int sent = send_complete_message(client_sock, &response);
    if(sent < 0) {
        log_message("SS", "Failed to send read response: %s", strerror(errno));
    }

    log_message("SS", "File read: %s (sent %d bytes)", msg->filename, sent);
}

// Helper function to trim whitespace from start and end of string
void trim_whitespace(char *str) {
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

// Helper function to parse a sentence into words array
// Returns the number of words parsed
// Words are sequences of non-whitespace characters separated by spaces
int parse_sentence_into_words(const char *sentence, char words[][MAX_WORD_LENGTH], int max_words) {
    if(!sentence || strlen(sentence) == 0) {
        return 0;
    }

    int word_count = 0;
    int i = 0;
    int len = strlen(sentence);

    while(i < len && word_count < max_words) {
        // Skip whitespace
        while(i < len && (sentence[i] == ' ' || sentence[i] == '\t' ||
                          sentence[i] == '\n' || sentence[i] == '\r')) {
            i++;
        }

        if(i >= len) break;

        // Extract word (sequence of non-whitespace characters)
        int word_start = i;
        int word_len = 0;
        while(i < len && sentence[i] != ' ' && sentence[i] != '\t' &&
              sentence[i] != '\n' && sentence[i] != '\r' &&
              word_len < MAX_WORD_LENGTH - 1) {
            i++;
            word_len++;
        }

        if(word_len > 0) {
            strncpy(words[word_count], sentence + word_start, word_len);
            words[word_count][word_len] = '\0';
            word_count++;
        }
    }

    return word_count;
}

void split_into_sentences(const char *content, char sentences[][MAX_SENTENCE_LENGTH], int *count) {
    *count = 0;
    int sent_idx = 0;
    int char_idx = 0;

    if(!content) {
        *count = 0;
        return;
    }

    for(int i = 0; content[i] != '\0'; i++) {
        // Bounds checking for sentence index and character index
        if(sent_idx >= 0 && sent_idx < MAX_FILES && char_idx >= 0 && char_idx < MAX_SENTENCE_LENGTH - 1) {
            sentences[sent_idx][char_idx++] = content[i];
        } else {
            // Skip if bounds exceeded
            if(sent_idx >= MAX_FILES) break;
            if(char_idx >= MAX_SENTENCE_LENGTH - 1) {
                // Current sentence is too long, skip remaining chars until delimiter
                continue;
            }
        }

        if(content[i] == '.' || content[i] == '!' || content[i] == '?') {
            if(sent_idx >= 0 && sent_idx < MAX_FILES && char_idx >= 0 && char_idx < MAX_SENTENCE_LENGTH) {
                sentences[sent_idx][char_idx] = '\0';
                // Trim whitespace from the sentence
                trim_whitespace(sentences[sent_idx]);
                sent_idx++;
                char_idx = 0;
            }

            if(sent_idx >= MAX_FILES) break;
        }
    }

    if(char_idx > 0 && sent_idx >= 0 && sent_idx < MAX_FILES && char_idx < MAX_SENTENCE_LENGTH) {
        sentences[sent_idx][char_idx] = '\0';
        // Trim whitespace from the last sentence
        trim_whitespace(sentences[sent_idx]);
        sent_idx++;
    }

    *count = sent_idx;
}

void handle_write(int client_sock, Message *msg) {
    log_message("SS", "handle_write called for %s sentence %d", msg->filename, msg->sentence_num);
    char filepath[MAX_PATH_LENGTH];
    // Check if folder path is provided in msg->data (before word updates start)
    // Store original folder path before msg->data gets overwritten
    char folder_path[MAX_PATH_LENGTH] = "";
    if(msg->data[0] != '\0' && strchr(msg->data, '/') == NULL && strchr(msg->data, ' ') == NULL) {
        strncpy(folder_path, msg->data, MAX_PATH_LENGTH - 1);
        folder_path[MAX_PATH_LENGTH - 1] = '\0';
        get_file_path_with_folder(msg->filename, folder_path, filepath);
    } else {
        get_file_path(msg->filename, filepath);
    }
    log_message("SS", "File path determined: %s", filepath);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Lock the sentence and update editor info
    log_message("SS", "Getting sentence lock...");
    pthread_mutex_t *lock = get_sentence_lock(msg->filename, msg->sentence_num, client_sock);
    log_message("SS", "Got sentence lock: %p", (void*)lock);

    // Update editor username for this lock (need to re-acquire global_lock)
    pthread_mutex_lock(&ss.global_lock);
    for(int i = 0; i < ss.lock_count; i++) {
        if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
           ss.sentence_locks[i].sentence_num == msg->sentence_num) {
            strncpy(ss.sentence_locks[i].editor_username, msg->username, MAX_USERNAME - 1);
            ss.sentence_locks[i].editor_username[MAX_USERNAME - 1] = '\0';
            break;
        }
    }
    pthread_mutex_unlock(&ss.global_lock);

    if(!lock) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Lock limit exceeded");
        send_complete_message(client_sock, &response);
        return;
    }

    if(pthread_mutex_trylock(lock) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SENTENCE_LOCKED;
        strcpy(response.data, "Sentence is locked for editing");
        send_complete_message(client_sock, &response);
        return;
    }

    // Mark this client as holding the lock
    pthread_mutex_lock(&ss.global_lock);
    for(int i = 0; i < ss.lock_count; i++) {
        if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
           ss.sentence_locks[i].sentence_num == msg->sentence_num) {
            ss.sentence_locks[i].client_sock = client_sock;
            ss.sentence_locks[i].lock_time = time(NULL);
            break;
        }
    }
    pthread_mutex_unlock(&ss.global_lock);

    // Read current file content
    FILE *fp = fopen(filepath, "r");
    char content[MAX_BUFFER_SIZE] = "";
    if(fp) {
        size_t bytes_read = fread(content, 1, MAX_BUFFER_SIZE - 1, fp);
        content[bytes_read] = '\0';
        fclose(fp);
    }

    // Save for undo
    char undo_path[MAX_PATH_LENGTH];
    sprintf(undo_path, "%s%s", filepath, UNDO_SUFFIX);
    fp = fopen(undo_path, "w");
    if(fp) {
        fwrite(content, 1, strlen(content), fp);
        fclose(fp);
    }

    // Split into sentences
    // Use dynamic allocation to avoid stack overflow (MAX_FILES * MAX_SENTENCE_LENGTH is ~2MB)
    char (*sentences)[MAX_SENTENCE_LENGTH] = malloc(MAX_FILES * sizeof(*sentences));
    if(!sentences) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Memory allocation failed");
        send_complete_message(client_sock, &response);
        pthread_mutex_lock(&ss.global_lock);
        for(int i = 0; i < ss.lock_count; i++) {
            if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
               ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                ss.sentence_locks[i].client_sock = -1;
                break;
            }
        }
        pthread_mutex_unlock(&ss.global_lock);
        pthread_mutex_unlock(lock);
        return;
    }
    int sentence_count;
    split_into_sentences(content, sentences, &sentence_count);

    // Save original sentence count for concurrent write detection
    int original_sentence_count = sentence_count;

    // Validate sentence index: must be within valid range [0, sentence_count]
    // Allow writing to existing sentences: sentence_num < sentence_count
    // Allow appending new sentence: sentence_num == sentence_count
    // Reject skipping sentences: sentence_num > sentence_count
    // Special case: sentence_num == 0 and sentence_count == 0 is valid (writing first sentence to empty file)
    if(msg->sentence_num < 0 || msg->sentence_num > sentence_count) {
        free(sentences);
        response.operation = OP_ERROR;
        response.error_code = ERR_INDEX_OUT_OF_RANGE;
        sprintf(response.data, "Sentence index out of range (file has %d sentences, requested %d)", sentence_count, msg->sentence_num);
        send_complete_message(client_sock, &response);

        // Release lock and clear client association
        pthread_mutex_lock(&ss.global_lock);
        for(int i = 0; i < ss.lock_count; i++) {
            if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
               ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                ss.sentence_locks[i].client_sock = -1;
                break;
            }
        }
        pthread_mutex_unlock(&ss.global_lock);
        pthread_mutex_unlock(lock);
        return;
    }

    // If writing to a new sentence at the end (appending)
    if(msg->sentence_num == sentence_count) {
        // Check if we can append: if there are existing sentences, the last one must end with a delimiter
        if(sentence_count > 0) {
            // Check if the last sentence ends with a delimiter
            int last_sent_idx = sentence_count - 1;
            int last_sent_len = strlen(sentences[last_sent_idx]);
            int has_delimiter = 0;

            if(last_sent_len > 0) {
                char last_char = sentences[last_sent_idx][last_sent_len - 1];
                if(last_char == '.' || last_char == '!' || last_char == '?') {
                    has_delimiter = 1;
                }
            }

            if(!has_delimiter) {
                // Cannot append: last sentence doesn't end with delimiter
                free(sentences);
                response.operation = OP_ERROR;
                response.error_code = ERR_INDEX_OUT_OF_RANGE;
                strcpy(response.data, "Sentence index out of range");
                send_complete_message(client_sock, &response);

                // Release lock and clear client association
                pthread_mutex_lock(&ss.global_lock);
                for(int i = 0; i < ss.lock_count; i++) {
                    if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
                       ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                        ss.sentence_locks[i].client_sock = -1;
                        break;
                    }
                }
                pthread_mutex_unlock(&ss.global_lock);
                pthread_mutex_unlock(lock);
                return;
            }
        }

        // Appending a new sentence - initialize empty sentence
        if(sentence_count >= 0 && sentence_count < MAX_FILES) {
            sentences[sentence_count][0] = '\0';
            sentence_count++;
        } else {
            free(sentences);
            response.operation = OP_ERROR;
            response.error_code = ERR_INDEX_OUT_OF_RANGE;
            strcpy(response.data, "Sentence index out of range");
            send_complete_message(client_sock, &response);
            pthread_mutex_lock(&ss.global_lock);
            for(int i = 0; i < ss.lock_count; i++) {
                if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
                   ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                    ss.sentence_locks[i].client_sock = -1;
                    break;
                }
            }
            pthread_mutex_unlock(&ss.global_lock);
            pthread_mutex_unlock(lock);
            return;
        }
    }

    // Parse the existing sentence into words (if it exists)
    // This allows us to insert words at arbitrary positions
    char words[200][MAX_WORD_LENGTH];  // Increased size to allow expansion
    // Initialize entire array to zeros (empty strings)
    memset(words, 0, sizeof(words));
    int word_count = 0;

    // Get the current sentence content
    if(msg->sentence_num >= 0 && msg->sentence_num < sentence_count && msg->sentence_num < MAX_FILES) {
        // Parse existing sentence into words
        word_count = parse_sentence_into_words(sentences[msg->sentence_num], words, 200);
        log_message("SS", "Parsed sentence %d into %d words: '%s'",
                    msg->sentence_num, word_count, sentences[msg->sentence_num]);
    } else if(msg->sentence_num >= 0 && msg->sentence_num < MAX_FILES) {
        // New sentence - start with empty word array
        word_count = 0;
    } else {
        free(sentences);
        response.operation = OP_ERROR;
        response.error_code = ERR_INDEX_OUT_OF_RANGE;
        strcpy(response.data, "Invalid sentence number");
        send_complete_message(client_sock, &response);
        pthread_mutex_lock(&ss.global_lock);
        for(int i = 0; i < ss.lock_count; i++) {
            if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
               ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                ss.sentence_locks[i].client_sock = -1;
                break;
            }
        }
        pthread_mutex_unlock(&ss.global_lock);
        pthread_mutex_unlock(lock);
        return;
    }

    // Send ACK and wait for word updates
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, "Write session started. Send words or ETIRW to finish.");
    send_complete_message(client_sock, &response);

    log_message("SS", "Write session started for %s sentence %d (current word count: %d)",
                msg->filename, msg->sentence_num, word_count);

    // Receive word updates until ETIRW
    while(1) {
        Message update;
        int bytes = recv_complete_message(client_sock, &update);

        if(bytes <= 0) {
            // Client disconnected - release lock
            log_message("SS", "Client disconnected during WRITE for %s sentence %d",
                        msg->filename, msg->sentence_num);

            pthread_mutex_lock(&ss.global_lock);
            for(int i = 0; i < ss.lock_count; i++) {
                if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
                   ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                    ss.sentence_locks[i].client_sock = -1;
                    break;
                }
            }
            pthread_mutex_unlock(&ss.global_lock);
            pthread_mutex_unlock(lock);
            return;
        }

        // Check for ETIRW command (end write session)
        // Trim whitespace from update.data before comparison
        char trimmed_data[MAX_BUFFER_SIZE];
        strncpy(trimmed_data, update.data, MAX_BUFFER_SIZE - 1);
        trimmed_data[MAX_BUFFER_SIZE - 1] = '\0';
        // Remove trailing whitespace
        int trimmed_len = strlen(trimmed_data);
        while(trimmed_len > 0 && (trimmed_data[trimmed_len-1] == ' ' || trimmed_data[trimmed_len-1] == '\t' || 
                          trimmed_data[trimmed_len-1] == '\n' || trimmed_data[trimmed_len-1] == '\r')) {
            trimmed_data[--trimmed_len] = '\0';
        }
        
        if(strcasecmp(trimmed_data, "ETIRW") == 0) {
            log_message("SS", "Received ETIRW command, finalizing write");
            break;
        }

        // Parse word update: "word_index content" (content can contain spaces)
        int word_idx;
        char word_content[MAX_WORD_LENGTH];

        // Re-initialize response for each iteration
        memset(&response, 0, sizeof(Message));
        
        // Find the first space to separate index from content
        char *space_pos = strchr(update.data, ' ');
        if(!space_pos) {
            response.operation = OP_ERROR;
            response.error_code = ERR_INVALID_OPERATION;
            sprintf(response.data, "Invalid format. Use: <index> <word> (received: '%s')", update.data);
            send_complete_message(client_sock, &response);
            continue;
        }

        // Extract index
        if(sscanf(update.data, "%d", &word_idx) != 1) {
            response.operation = OP_ERROR;
            response.error_code = ERR_INVALID_OPERATION;
            strcpy(response.data, "Invalid format. Use: <index> <word>");
            send_complete_message(client_sock, &response);
            continue;
        }

        // Extract content (everything after the first space)
        space_pos++; // Skip the space
        strncpy(word_content, space_pos, MAX_WORD_LENGTH - 1);
        word_content[MAX_WORD_LENGTH - 1] = '\0';

        // Trim trailing newline if present
        int len = strlen(word_content);
        if(len > 0 && word_content[len-1] == '\n') {
            word_content[len-1] = '\0';
        }

        // Validate word index: must be non-negative and within reasonable bounds
        if(word_idx < 0) {
            memset(&response, 0, sizeof(Message)); // Re-initialize
            response.operation = OP_ERROR;
            response.error_code = ERR_INDEX_OUT_OF_RANGE;
            sprintf(response.data, "Word index cannot be negative (got %d)", word_idx);
            send_complete_message(client_sock, &response);
            continue;
        }

        if(word_idx >= 200) {
            memset(&response, 0, sizeof(Message)); // Re-initialize
            response.operation = OP_ERROR;
            response.error_code = ERR_INDEX_OUT_OF_RANGE;
            sprintf(response.data, "Word index out of range (max 199, got %d)", word_idx);
            send_complete_message(client_sock, &response);
            continue;
        }

        // Handle insertion/update at the specified index
        // If inserting at an existing index, shift words forward
        // If inserting beyond current size, expand array (gaps remain empty)
        if(word_idx < word_count) {
            // Inserting at an existing position: shift words from this index forward
            // Count words in the content to determine how many positions it occupies
            int words_in_content = 1;  // At least 1 word
            int in_word = 0;
            for(int i = 0; word_content[i] != '\0'; i++) {
                if(word_content[i] != ' ' && word_content[i] != '\t' && word_content[i] != '\n') {
                    if(!in_word) {
                        words_in_content++;
                        in_word = 1;
                    }
                } else {
                    in_word = 0;
                }
            }
            // words_in_content now counts spaces+1, but we want actual word count
            // Re-count properly
            words_in_content = 0;
            in_word = 0;
            for(int i = 0; word_content[i] != '\0'; i++) {
                if(word_content[i] != ' ' && word_content[i] != '\t' && word_content[i] != '\n' && word_content[i] != '\r') {
                    if(!in_word) {
                        words_in_content++;
                        in_word = 1;
                    }
                } else {
                    in_word = 0;
                }
            }

            // Shift words to the right by words_in_content positions
            int shift_amount = words_in_content;
            int new_word_count = word_count + shift_amount;
            if(new_word_count > 200) {
                response.operation = OP_ERROR;
                response.error_code = ERR_SERVER_ERROR;
                strcpy(response.data, "Too many words in sentence");
                send_complete_message(client_sock, &response);
                continue;
            }

            // Shift words to the right to make room for the new content
            // Shift from the end backwards to avoid overwriting
            for(int i = word_count - 1; i >= word_idx; i--) {
                int new_pos = i + shift_amount;
                if(new_pos < 200 && i < 200) {
                    strncpy(words[new_pos], words[i], MAX_WORD_LENGTH - 1);
                    words[new_pos][MAX_WORD_LENGTH - 1] = '\0';
                }
            }

            // Clear the positions that will be occupied by the new content
            // (The content is stored as one entry, but occupies multiple positions conceptually)
            // Actually, we store it at word_idx, and the gaps represent the other word positions
            for(int i = word_idx + 1; i < word_idx + shift_amount && i < 200; i++) {
                words[i][0] = '\0';  // Mark as gap
            }

            // Now insert the new word content at the specified position
            strncpy(words[word_idx], word_content, MAX_WORD_LENGTH - 1);
            words[word_idx][MAX_WORD_LENGTH - 1] = '\0';

            word_count = new_word_count;
        } else {
            // Inserting beyond current size: insert at the specified index (creating gaps)
            // When inserting at index N where N >= word_count, insert at position N
            // Gaps (empty words) between word_count and N will be skipped during rebuild
            if(word_idx >= 200) {
                memset(&response, 0, sizeof(Message)); // Re-initialize
                response.operation = OP_ERROR;
                response.error_code = ERR_INDEX_OUT_OF_RANGE;
                sprintf(response.data, "Word index out of range (max 199, got %d)", word_idx);
                send_complete_message(client_sock, &response);
                continue;
            }

            // Insert at the specified index (beyond current word_count)
            // This creates gaps which will be skipped during sentence rebuild
            strncpy(words[word_idx], word_content, MAX_WORD_LENGTH - 1);
            words[word_idx][MAX_WORD_LENGTH - 1] = '\0';

            // Update word_count to accommodate this index
            word_count = word_idx + 1;
        }

        log_message("SS", "Updated word at index %d: '%s' (total words: %d)",
                    word_idx, word_content, word_count);

        // Check if this word contains a sentence delimiter
        int has_delimiter = 0;
        for(int i = 0; word_content[i] != '\0'; i++) {
            if(word_content[i] == '.' || word_content[i] == '!' || word_content[i] == '?') {
                has_delimiter = 1;
                break;
            }
        }

        memset(&response, 0, sizeof(Message)); // Re-initialize for each response
        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;

        if(has_delimiter) {
            sprintf(response.data, "ACK - Delimiter detected. New sentence will be created.");
        } else {
            strcpy(response.data, "ACK");
        }

        send_complete_message(client_sock, &response);
    }

    // Rebuild the sentence from words array
    // Skip empty words (gaps) and concatenate non-empty words
    char new_sentence_content[MAX_SENTENCE_LENGTH] = "";
    int first_word = 1;
    for(int i = 0; i < word_count; i++) {
        // Skip empty words (these are gaps from non-sequential insertion)
        if(strlen(words[i]) > 0) {
            if(!first_word) {
                strcat(new_sentence_content, " ");
            }
            strcat(new_sentence_content, words[i]);
            first_word = 0;
        }
    }

    log_message("SS", "Built sentence from %d words: '%s'", word_count, new_sentence_content);

    // Re-read file content after ETIRW to detect concurrent changes
    // This ensures we have the latest state before writing
    char current_content[MAX_BUFFER_SIZE] = "";
    fp = fopen(filepath, "r");
    if(fp) {
        size_t bytes_read = fread(current_content, 1, MAX_BUFFER_SIZE - 1, fp);
        current_content[bytes_read] = '\0';
        fclose(fp);
    }

    // Re-split into sentences with current content
    // Use dynamic allocation to avoid stack overflow
    char (*current_sentences)[MAX_SENTENCE_LENGTH] = malloc(MAX_FILES * sizeof(*current_sentences));
    if(!current_sentences) {
        free(sentences);
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Memory allocation failed");
        send_complete_message(client_sock, &response);
        pthread_mutex_lock(&ss.global_lock);
        for(int i = 0; i < ss.lock_count; i++) {
            if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
               ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                ss.sentence_locks[i].client_sock = -1;
                break;
            }
        }
        pthread_mutex_unlock(&ss.global_lock);
        pthread_mutex_unlock(lock);
        return;
    }
    int current_sentence_count;
    split_into_sentences(current_content, current_sentences, &current_sentence_count);

    // Verify sentence count hasn't changed dramatically (concurrent write detection)
    // Compare against ORIGINAL sentence count, not the modified one
    if(current_sentence_count != original_sentence_count) {
        log_message("SS", "Warning: Sentence count changed from %d to %d (concurrent write detected)",
                    original_sentence_count, current_sentence_count);

        // Verify the sentence we're editing still exists
        if(msg->sentence_num >= current_sentence_count) {
            free(sentences);
            free(current_sentences);
            response.operation = OP_ERROR;
            response.error_code = ERR_INDEX_OUT_OF_RANGE;
            strcpy(response.data, "Sentence index out of range (file modified concurrently)");
            send_complete_message(client_sock, &response);

            // Release lock
            pthread_mutex_lock(&ss.global_lock);
            for(int i = 0; i < ss.lock_count; i++) {
                if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
                   ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                    ss.sentence_locks[i].client_sock = -1;
                    break;
                }
            }
            pthread_mutex_unlock(&ss.global_lock);
            pthread_mutex_unlock(lock);
            return;
        }

        // Update sentence count to current
        sentence_count = current_sentence_count;
    }

    // Copy current sentences to working array
    // Ensure bounds checking
    int copy_limit = (sentence_count < MAX_FILES) ? sentence_count : MAX_FILES;
    for(int i = 0; i < copy_limit; i++) {
        if(i >= 0 && i < MAX_FILES) {
            strncpy(sentences[i], current_sentences[i], MAX_SENTENCE_LENGTH - 1);
            sentences[i][MAX_SENTENCE_LENGTH - 1] = '\0';
        }
    }

    // Replace the sentence we're editing
    // Ensure msg->sentence_num is valid
    if(msg->sentence_num >= 0 && msg->sentence_num < sentence_count && msg->sentence_num < MAX_FILES) {
        strncpy(sentences[msg->sentence_num], new_sentence_content, MAX_SENTENCE_LENGTH - 1);
        sentences[msg->sentence_num][MAX_SENTENCE_LENGTH - 1] = '\0';
    } else if(msg->sentence_num >= 0 && msg->sentence_num == sentence_count && sentence_count < MAX_FILES) {
        // Adding new sentence at end
        strncpy(sentences[sentence_count], new_sentence_content, MAX_SENTENCE_LENGTH - 1);
        sentences[sentence_count][MAX_SENTENCE_LENGTH - 1] = '\0';
        sentence_count++;
    } else {
            free(sentences);
            free(current_sentences);
            // temp_sentences not allocated yet at this point
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Maximum sentence limit reached");
            send_complete_message(client_sock, &response);
            pthread_mutex_lock(&ss.global_lock);
            for(int i = 0; i < ss.lock_count; i++) {
                if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
                   ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                    ss.sentence_locks[i].client_sock = -1;
                    break;
                }
            }
            pthread_mutex_unlock(&ss.global_lock);
            pthread_mutex_unlock(lock);
            return;
    }

    // Check for sentence delimiters in the new content
    // Use dynamic allocation to avoid stack overflow
    char (*temp_sentences)[MAX_SENTENCE_LENGTH] = malloc(MAX_FILES * sizeof(*temp_sentences));
    if(!temp_sentences) {
        free(sentences);
        free(current_sentences);
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Memory allocation failed");
        send_complete_message(client_sock, &response);
        pthread_mutex_lock(&ss.global_lock);
        for(int i = 0; i < ss.lock_count; i++) {
            if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
               ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                ss.sentence_locks[i].client_sock = -1;
                break;
            }
        }
        pthread_mutex_unlock(&ss.global_lock);
        pthread_mutex_unlock(lock);
        return;
    }
    int temp_count;
    split_into_sentences(new_sentence_content, temp_sentences, &temp_count);

    int sentences_to_add = 0;
    if(temp_count > 1) {
        log_message("SS", "Delimiter detected: splitting into %d sentences", temp_count);
        sentences_to_add = temp_count - 1;

        // Check bounds before shifting
        if(sentence_count + sentences_to_add > MAX_FILES) {
            free(sentences);
            free(current_sentences);
            free(temp_sentences);
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Maximum sentence limit would be exceeded");
            send_complete_message(client_sock, &response);
            pthread_mutex_lock(&ss.global_lock);
            for(int i = 0; i < ss.lock_count; i++) {
                if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
                   ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                    ss.sentence_locks[i].client_sock = -1;
                    break;
                }
            }
            pthread_mutex_unlock(&ss.global_lock);
            pthread_mutex_unlock(lock);
            return;
        }

        // Shift sentences after the current one forward (with bounds checking)
        // Only shift if there are sentences after the current one
        if(sentence_count > msg->sentence_num + 1) {
            for(int i = sentence_count - 1; i > msg->sentence_num; i--) {
                int new_pos = i + sentences_to_add;
                if(new_pos >= 0 && new_pos < MAX_FILES && i >= 0 && i < MAX_FILES) {
                    strncpy(sentences[new_pos], sentences[i], MAX_SENTENCE_LENGTH - 1);
                    sentences[new_pos][MAX_SENTENCE_LENGTH - 1] = '\0';
                }
            }
        }

        // Insert new sentences from the split
        for(int i = 0; i < temp_count && (msg->sentence_num + i) < MAX_FILES; i++) {
            strncpy(sentences[msg->sentence_num + i], temp_sentences[i], MAX_SENTENCE_LENGTH - 1);
            sentences[msg->sentence_num + i][MAX_SENTENCE_LENGTH - 1] = '\0';
            log_message("SS", "  Sentence %d: '%s'", msg->sentence_num + i, temp_sentences[i]);
        }

        sentence_count += sentences_to_add;
        log_message("SS", "Total sentences after split: %d", sentence_count);

        // Update locks for sentences that shifted
        if(sentences_to_add > 0) {
            update_locks_after_split(msg->filename, msg->sentence_num, temp_count);
        }
    }

    // Atomic write: Write to temporary file first, then rename
    char temp_filepath[MAX_PATH_LENGTH + 10];
    sprintf(temp_filepath, "%s.tmp", filepath);

    long file_size = 0;
    fp = fopen(temp_filepath, "w");
    if(!fp) {
        free(sentences);
        free(current_sentences);
        free(temp_sentences);
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to create temporary file");
        send_complete_message(client_sock, &response);
        pthread_mutex_lock(&ss.global_lock);
        for(int i = 0; i < ss.lock_count; i++) {
            if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
               ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                ss.sentence_locks[i].client_sock = -1;
                break;
            }
        }
        pthread_mutex_unlock(&ss.global_lock);
        pthread_mutex_unlock(lock);
        return;
    }

    // Write sentences without adding spaces between them (preserve original format)
    for(int i = 0; i < sentence_count; i++) {
        fprintf(fp, "%s", sentences[i]);
        file_size += strlen(sentences[i]);
    }
    fclose(fp);

    // Atomically replace the original file with the temporary file
    if(rename(temp_filepath, filepath) != 0) {
        free(sentences);
        free(current_sentences);
        free(temp_sentences);
        log_message("SS", "Failed to rename temp file to final file: %s", strerror(errno));
        remove(temp_filepath); // Clean up temp file
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to finalize write");
        send_complete_message(client_sock, &response);
        pthread_mutex_lock(&ss.global_lock);
        for(int i = 0; i < ss.lock_count; i++) {
            if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
               ss.sentence_locks[i].sentence_num == msg->sentence_num) {
                ss.sentence_locks[i].client_sock = -1;
                break;
            }
        }
        pthread_mutex_unlock(&ss.global_lock);
        pthread_mutex_unlock(lock);
        return;
    }

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;

    if(temp_count > 1) {
        sprintf(response.data, "Write Successful! Created %d sentences from delimiters.", temp_count);
    } else {
        strcpy(response.data, "Write Successful!");
    }

    send_complete_message(client_sock, &response);

    // Clear client association and release lock
    pthread_mutex_lock(&ss.global_lock);
    for(int i = 0; i < ss.lock_count; i++) {
        if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
           ss.sentence_locks[i].sentence_num == msg->sentence_num) {
            ss.sentence_locks[i].client_sock = -1;
            ss.sentence_locks[i].lock_time = 0;
            break;
        }
    }
    pthread_mutex_unlock(&ss.global_lock);
    pthread_mutex_unlock(lock);

    // Free allocated memory
    free(sentences);
    free(current_sentences);
    free(temp_sentences);

    log_message("SS", "File written: %s (sentence %d, %d words, %ld bytes, %d total sentences)",
                msg->filename, msg->sentence_num, word_count, file_size, sentence_count);
}

void handle_delete(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    // For delete, we need to search in all possible locations
    // Try root first (backward compatible), then try with folder if provided
    get_file_path(msg->filename, filepath);

    // If file not found and folder path might be in msg->data, try with folder
    if(access(filepath, F_OK) != 0 && msg->data[0] != '\0' &&
       strchr(msg->data, '/') == NULL && strchr(msg->data, ' ') == NULL) {
        get_file_path_with_folder(msg->filename, msg->data, filepath);
    }

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    if(remove(filepath) == 0) {
        // Also remove undo file
        char undo_path[MAX_PATH_LENGTH];
        sprintf(undo_path, "%s%s", filepath, UNDO_SUFFIX);
        remove(undo_path);

        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;
        sprintf(response.data, "File '%s' deleted successfully!", msg->filename);
        log_message("SS", "File deleted: %s", msg->filename);
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "Failed to delete file");
    }

    send_complete_message(client_sock, &response);
}

void handle_stream(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    // Check if folder path is provided in msg->data
    if(msg->data[0] != '\0' && strchr(msg->data, '/') == NULL && strchr(msg->data, ' ') == NULL) {
        get_file_path_with_folder(msg->filename, msg->data, filepath);
    } else {
        get_file_path(msg->filename, filepath);
    }

    FILE *fp = fopen(filepath, "r");
    if(!fp) {
        Message response;
        memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        return;
    }

    char content[MAX_BUFFER_SIZE] = "";
    size_t bytes_read = fread(content, 1, MAX_BUFFER_SIZE - 1, fp);
    content[bytes_read] = '\0';
    fclose(fp);

    // Tokenize words properly - a word is a sequence of non-whitespace ASCII characters
    int i = 0;
    while(i < (int)bytes_read) {
        // Skip whitespace
        while(i < (int)bytes_read && (content[i] == ' ' || content[i] == '\t' ||
                                       content[i] == '\n' || content[i] == '\r')) {
            i++;
        }

        if(i >= (int)bytes_read) break;

        // Extract word
        char word[MAX_WORD_LENGTH];
        int word_len = 0;
        while(i < (int)bytes_read && content[i] != ' ' && content[i] != '\t' &&
              content[i] != '\n' && content[i] != '\r' && word_len < MAX_WORD_LENGTH - 1) {
            word[word_len++] = content[i++];
        }
        word[word_len] = '\0';

        if(word_len > 0) {
            // Send word
            Message response;
            memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
            response.operation = OP_ACK;
            response.error_code = ERR_SUCCESS;
            strncpy(response.data, word, MAX_BUFFER_SIZE - 1);

            if(send_complete_message(client_sock, &response) <= 0) {
                log_message("SS", "Stream interrupted for %s", msg->filename);
                return;
            }

            // 0.1 second delay AFTER sending each word
            usleep(100000);
        }
    }

    // Send end marker
    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, "STREAM_END");
    send_complete_message(client_sock, &response);

    log_message("SS", "File streamed: %s", msg->filename);
}

void handle_undo(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    char undo_path[MAX_PATH_LENGTH];
    // Check if folder path is provided in msg->data
    if(msg->data[0] != '\0' && strchr(msg->data, '/') == NULL && strchr(msg->data, ' ') == NULL) {
        get_file_path_with_folder(msg->filename, msg->data, filepath);
    } else {
        get_file_path(msg->filename, filepath);
    }
    sprintf(undo_path, "%s%s", filepath, UNDO_SUFFIX);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    FILE *fp = fopen(undo_path, "r");
    if(!fp) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "No undo history available");
        send_complete_message(client_sock, &response);
        return;
    }

    char content[MAX_BUFFER_SIZE] = "";
    size_t bytes_read = fread(content, 1, MAX_BUFFER_SIZE - 1, fp);
    content[bytes_read] = '\0';
    fclose(fp);

    // Restore file
    fp = fopen(filepath, "w");
    if(fp) {
        fwrite(content, 1, strlen(content), fp);
        fclose(fp);

        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;
        strcpy(response.data, "Undo Successful!");
        log_message("SS", "Undo performed: %s", msg->filename);
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to undo");
    }

    send_complete_message(client_sock, &response);
}

void handle_exec_request(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    get_file_path(msg->filename, filepath);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    FILE *fp = fopen(filepath, "r");
    if(!fp) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        send_complete_message(client_sock, &response);
        return;
    }

    // Send file content to NM for execution
    char content[MAX_BUFFER_SIZE] = "";
    size_t bytes_read = fread(content, 1, MAX_BUFFER_SIZE - 1, fp);
    content[bytes_read] = '\0';
    fclose(fp);

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, content);
    send_complete_message(client_sock, &response);

    log_message("SS", "File sent for execution: %s", msg->filename);
}

void handle_checkpoint(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    get_file_path(msg->filename, filepath);

    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse checkpoint tag from msg->data
    char checkpoint_tag[MAX_FILENAME];
    strncpy(checkpoint_tag, msg->data, MAX_FILENAME - 1);
    checkpoint_tag[MAX_FILENAME - 1] = '\0';

    // Read current file content
    FILE *fp = fopen(filepath, "r");
    if(!fp) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "File not found");
        send_complete_message(client_sock, &response);
        return;
    }

    char content[MAX_BUFFER_SIZE] = "";
    size_t bytes_read = fread(content, 1, MAX_BUFFER_SIZE - 1, fp);
    content[bytes_read] = '\0';
    fclose(fp);

    // Create checkpoint directory for this file
    char checkpoint_dir[MAX_PATH_LENGTH];
    sprintf(checkpoint_dir, "%s/%s/%s", STORAGE_DIR, CHECKPOINT_DIR, msg->filename);
    mkdir(checkpoint_dir, 0777);

    // Create checkpoint file
    char checkpoint_path[MAX_PATH_LENGTH];
    sprintf(checkpoint_path, "%s/%s", checkpoint_dir, checkpoint_tag);

    fp = fopen(checkpoint_path, "w");
    if(fp) {
        fwrite(content, 1, strlen(content), fp);
        fclose(fp);

        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;
        sprintf(response.data, "%ld", (long)strlen(content));
        log_message("SS", "Checkpoint created: %s for %s (%ld bytes)", checkpoint_tag, msg->filename, (long)strlen(content));
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to create checkpoint");
    }

    send_complete_message(client_sock, &response);
}

void handle_view_checkpoint(int client_sock, Message *msg) {
    // Checkpoint path doesn't use folder - checkpoints are stored separately
    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse checkpoint tag from msg->data
    char checkpoint_tag[MAX_FILENAME];
    strncpy(checkpoint_tag, msg->data, MAX_FILENAME - 1);
    checkpoint_tag[MAX_FILENAME - 1] = '\0';

    // Build checkpoint path
    char checkpoint_path[MAX_PATH_LENGTH];
    sprintf(checkpoint_path, "%s/%s/%s/%s", STORAGE_DIR, CHECKPOINT_DIR, msg->filename, checkpoint_tag);

    FILE *fp = fopen(checkpoint_path, "r");
    if(!fp) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "Checkpoint not found");
        send_complete_message(client_sock, &response);
        return;
    }

    char content[MAX_BUFFER_SIZE] = "";
    size_t bytes_read = fread(content, 1, MAX_BUFFER_SIZE - 1, fp);
    content[bytes_read] = '\0';
    fclose(fp);

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strncpy(response.data, content, MAX_BUFFER_SIZE - 1);
    send_complete_message(client_sock, &response);

    log_message("SS", "Checkpoint viewed: %s for %s", checkpoint_tag, msg->filename);
}

void handle_revert(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse folder path and checkpoint tag from msg->data
    // Format: "FOLDER|folder_path|TAG|checkpoint_tag" or "FOLDER||TAG|checkpoint_tag"
    char folder_path[MAX_PATH_LENGTH] = "";
    char checkpoint_tag[MAX_FILENAME];

    if(strncmp(msg->data, "FOLDER|", 7) == 0) {
        // New format with folder path
        char *folder_start = msg->data + 7;
        char *folder_end = strstr(folder_start, "|TAG|");
        if(folder_end) {
            int folder_len = folder_end - folder_start;
            if(folder_len > 0) {
                strncpy(folder_path, folder_start, folder_len);
                folder_path[folder_len] = '\0';
            }
            strcpy(checkpoint_tag, folder_end + 5);
        } else {
            // Fallback: try to parse as just checkpoint tag
            strncpy(checkpoint_tag, msg->data, MAX_FILENAME - 1);
            checkpoint_tag[MAX_FILENAME - 1] = '\0';
        }
    } else {
        // Backward compatible: just checkpoint tag
        strncpy(checkpoint_tag, msg->data, MAX_FILENAME - 1);
        checkpoint_tag[MAX_FILENAME - 1] = '\0';
    }

    // Get file path with folder if present
    if(folder_path[0] != '\0') {
        get_file_path_with_folder(msg->filename, folder_path, filepath);
    } else {
        get_file_path(msg->filename, filepath);
    }

    // Build checkpoint path
    char checkpoint_path[MAX_PATH_LENGTH];
    sprintf(checkpoint_path, "%s/%s/%s/%s", STORAGE_DIR, CHECKPOINT_DIR, msg->filename, checkpoint_tag);

    FILE *fp = fopen(checkpoint_path, "r");
    if(!fp) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        strcpy(response.data, "Checkpoint not found");
        send_complete_message(client_sock, &response);
        return;
    }

    // Read checkpoint content
    char content[MAX_BUFFER_SIZE] = "";
    size_t bytes_read = fread(content, 1, MAX_BUFFER_SIZE - 1, fp);
    content[bytes_read] = '\0';
    fclose(fp);

    // Save current file for undo
    char undo_path[MAX_PATH_LENGTH];
    sprintf(undo_path, "%s%s", filepath, UNDO_SUFFIX);
    fp = fopen(filepath, "r");
    if(fp) {
        char current_content[MAX_BUFFER_SIZE] = "";
        fread(current_content, 1, MAX_BUFFER_SIZE - 1, fp);
        fclose(fp);
        fp = fopen(undo_path, "w");
        if(fp) {
            fwrite(current_content, 1, strlen(current_content), fp);
            fclose(fp);
        }
    }

    // Restore file from checkpoint
    fp = fopen(filepath, "w");
    if(fp) {
        fwrite(content, 1, strlen(content), fp);
        fclose(fp);

        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;
        strcpy(response.data, "Revert Successful!");
        log_message("SS", "File reverted: %s to checkpoint %s", msg->filename, checkpoint_tag);
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to revert file");
    }

    send_complete_message(client_sock, &response);
}

void handle_create_folder(int client_sock, Message *msg) {
    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse folder path from msg->data
    char folder_path[MAX_PATH_LENGTH];
    strncpy(folder_path, msg->data, MAX_PATH_LENGTH - 1);
    folder_path[MAX_PATH_LENGTH - 1] = '\0';

    // Create folder directory structure
    char folder_full_path[MAX_PATH_LENGTH];
    sprintf(folder_full_path, "%s/%s", STORAGE_DIR, folder_path);

    // Create all parent directories if needed
    char *path = folder_full_path;
    char *slash = strchr(path + strlen(STORAGE_DIR) + 1, '/');
    while(slash) {
        *slash = '\0';
        mkdir(path, 0777);
        *slash = '/';
        slash = strchr(slash + 1, '/');
    }
    mkdir(folder_full_path, 0777);

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    sprintf(response.data, "Folder '%s' created successfully!", folder_path);
    send_complete_message(client_sock, &response);

    log_message("SS", "Folder created: %s", folder_path);
}

void handle_move_file(int client_sock, Message *msg) {
    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse old and new folder paths from msg->data
    // Format: "OLD_FOLDER|old_path|NEW_FOLDER|new_path" or just "new_path" (backward compat)
    char old_folder_path[MAX_PATH_LENGTH] = "";
    char target_folder[MAX_PATH_LENGTH] = "";

    log_message("SS", "handle_move_file: filename=%s, data='%s'", msg->filename, msg->data);

    if(strncmp(msg->data, "OLD_FOLDER|", 11) == 0) {
        // Parse structured format
        char *old_start = msg->data + 11;
        char *old_end = strstr(old_start, "|NEW_FOLDER|");
        if(old_end) {
            int old_len = old_end - old_start;
            if(old_len > 0) {
                strncpy(old_folder_path, old_start, old_len);
                old_folder_path[old_len] = '\0';
            }
            char *new_start = old_end + 12;
            strncpy(target_folder, new_start, MAX_PATH_LENGTH - 1);
            target_folder[MAX_PATH_LENGTH - 1] = '\0';
        }
    } else {
        // Backward compatible - assume old path is root, new path is in msg->data
        strncpy(target_folder, msg->data, MAX_PATH_LENGTH - 1);
        target_folder[MAX_PATH_LENGTH - 1] = '\0';
    }

    // Get current file path using old folder path
    char old_path[MAX_PATH_LENGTH];
    if(old_folder_path[0] != '\0') {
        get_file_path_with_folder(msg->filename, old_folder_path, old_path);
    } else {
        get_file_path(msg->filename, old_path);
    }

    // Get new file path
    char new_path[MAX_PATH_LENGTH];
    if(target_folder[0] != '\0') {
        get_file_path_with_folder(msg->filename, target_folder, new_path);
    } else {
        get_file_path(msg->filename, new_path);
    }

    log_message("SS", "handle_move_file: old_folder='%s', target_folder='%s', old_path='%s', new_path='%s'",
                old_folder_path, target_folder, old_path, new_path);

    // Check if source file exists
    FILE *test_fp = fopen(old_path, "r");
    if(!test_fp) {
        log_message("SS", "handle_move_file: Source file does not exist: %s (errno: %d)", old_path, errno);
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        sprintf(response.data, "Source file not found: %s", old_path);
        send_complete_message(client_sock, &response);
        return;
    }
    fclose(test_fp);

    // Create target folder if needed
    if(target_folder[0] != '\0') {
        char folder_full_path[MAX_PATH_LENGTH];
        sprintf(folder_full_path, "%s/%s", STORAGE_DIR, target_folder);
        mkdir(folder_full_path, 0777);
    }

    // Move file using rename
    if(rename(old_path, new_path) == 0) {
        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;
        sprintf(response.data, "File '%s' moved to folder '%s' successfully!", msg->filename, target_folder);
        log_message("SS", "File moved: %s from %s to %s", msg->filename, old_path, new_path);
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        sprintf(response.data, "Failed to move file: %s", strerror(errno));
        log_message("SS", "File move failed: %s -> %s (errno: %d - %s)", old_path, new_path, errno, strerror(errno));
    }

    send_complete_message(client_sock, &response);
}

void handle_sync_file(int client_sock, Message *msg) {
    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values

    // Parse folder path and content from msg->data
    // Format: "FOLDER|folder_path|CONTENT|file_content" or just file_content
    char folder_path[MAX_PATH_LENGTH] = "";
    char *file_content = msg->data;

    if(strncmp(msg->data, "FOLDER|", 7) == 0) {
        char *folder_start = msg->data + 7;
        char *folder_end = strstr(folder_start, "|CONTENT|");
        if(folder_end) {
            int folder_len = folder_end - folder_start;
            if(folder_len > 0) {
                strncpy(folder_path, folder_start, folder_len);
                folder_path[folder_len] = '\0';
            }
            file_content = folder_end + 9;
        }
    }

    char filepath[MAX_PATH_LENGTH];
    if(folder_path[0] != '\0') {
        get_file_path_with_folder(msg->filename, folder_path, filepath);
    } else {
        get_file_path(msg->filename, filepath);
    }

    // Write file content
    FILE *fp = fopen(filepath, "w");
    if(fp) {
        fwrite(file_content, 1, strlen(file_content), fp);
        fclose(fp);

        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;
        strcpy(response.data, "File synced successfully");
        log_message("SS", "File synced: %s", msg->filename);
    } else {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Failed to sync file");
    }

    send_complete_message(client_sock, &response);
}

void handle_get_file_list(int client_sock, Message *msg) {
    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    char result[MAX_BUFFER_SIZE] = "";
    int count = 0;

    // List all files in storage directory
    DIR *dir = opendir(STORAGE_DIR);
    if(dir) {
        struct dirent *entry;
        while((entry = readdir(dir)) != NULL && count < 100) {
            if(entry->d_name[0] != '.' && strcmp(entry->d_name, CHECKPOINT_DIR) != 0) {
                char filepath[MAX_PATH_LENGTH];
                sprintf(filepath, "%s/%s", STORAGE_DIR, entry->d_name);
                struct stat st;
                if(stat(filepath, &st) == 0 && S_ISREG(st.st_mode)) {
                    if(count > 0) strcat(result, "\n");
                    strcat(result, entry->d_name);
                    count++;
                }
            }
        }
        closedir(dir);
    }

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, result);
    send_complete_message(client_sock, &response);
}

// Background thread to send heartbeats to NM
void* send_heartbeat(void *arg) {
    while(1) {
        sleep(5); // Send heartbeat every 5 seconds

        int nm_sock = socket(AF_INET, SOCK_STREAM, 0);
        set_socket_timeout(nm_sock, 10); // 10 second timeout
        struct sockaddr_in nm_addr;
        nm_addr.sin_family = AF_INET;
        nm_addr.sin_port = htons(ss.nm_port);
        inet_pton(AF_INET, ss.nm_ip, &nm_addr.sin_addr);

        if(connect(nm_sock, (struct sockaddr*)&nm_addr, sizeof(nm_addr)) == 0) {
            Message heartbeat_msg;
            heartbeat_msg.operation = OP_HEARTBEAT;
            strcpy(heartbeat_msg.username, "SS");
            send_complete_message(nm_sock, &heartbeat_msg);

            Message response;
            recv_complete_message(nm_sock, &response);
            close(nm_sock);
        }
    }
    return NULL;
}

void handle_get_editors(int client_sock, Message *msg) {
    Message response;
    memset(&response, 0, sizeof(Message)); // Initialize to avoid garbage values
    char result[MAX_BUFFER_SIZE] = "";
    int found = 0;

    pthread_mutex_lock(&ss.global_lock);
    for(int i = 0; i < ss.lock_count; i++) {
        if(strcmp(ss.sentence_locks[i].filename, msg->filename) == 0 &&
           ss.sentence_locks[i].client_sock != -1 &&
           ss.sentence_locks[i].editor_username[0] != '\0') {
            char line[256];
            sprintf(line, "--> Sentence %d: %s\n",
                    ss.sentence_locks[i].sentence_num, ss.sentence_locks[i].editor_username);
            strcat(result, line);
            found = 1;
        }
    }
    pthread_mutex_unlock(&ss.global_lock);

    if(!found) {
        strcpy(result, "--> No active editors for this file\n");
    }

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, result);
    send_complete_message(client_sock, &response);
}

void* handle_connection(void *arg) {
    int client_sock = *(int*)arg;
    free(arg);

    // Get client connection info for logging
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    if(getpeername(client_sock, (struct sockaddr*)&addr, &addr_len) == 0) {
        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &addr.sin_addr, client_ip, sizeof(client_ip));
        int client_port = ntohs(addr.sin_port);
        log_message("SS", "Client connected: %s:%d (socket %d)",
                    client_ip, client_port, client_sock);
    }

    Message msg;
    while(recv_complete_message(client_sock, &msg) > 0) {
        log_message("SS", "Received operation %d for file %s (socket %d)",
                    msg.operation, msg.filename, client_sock);

        switch(msg.operation) {
            case OP_CREATE:
                handle_create(client_sock, &msg);
                break;
            case OP_READ:
                handle_read(client_sock, &msg);
                break;
            case OP_WRITE:
                handle_write(client_sock, &msg);
                break;
            case OP_DELETE:
                handle_delete(client_sock, &msg);
                break;
            case OP_STREAM:
                handle_stream(client_sock, &msg);
                break;
            case OP_UNDO:
                handle_undo(client_sock, &msg);
                break;
            case OP_EXEC:
                handle_exec_request(client_sock, &msg);
                break;
            case OP_CHECKPOINT:
                handle_checkpoint(client_sock, &msg);
                break;
            case OP_VIEWCHECKPOINT:
                handle_view_checkpoint(client_sock, &msg);
                break;
            case OP_REVERT:
                handle_revert(client_sock, &msg);
                break;
            case OP_CREATEFOLDER:
                handle_create_folder(client_sock, &msg);
                break;
            case OP_MOVE:
                handle_move_file(client_sock, &msg);
                break;
            case OP_SYNC_FILE:
                handle_sync_file(client_sock, &msg);
                break;
            case OP_GET_FILE_LIST:
                handle_get_file_list(client_sock, &msg);
                break;
            case OP_GET_EDITORS:
                handle_get_editors(client_sock, &msg);
                break;
            case OP_INFO:
                // Check if this is a size request or word count request
                if(strcmp(msg.data, "GET_SIZE") == 0) {
                    char filepath[MAX_PATH_LENGTH];
                    get_file_path(msg.filename, filepath);

                    struct stat st;
                    Message response;
                    if(stat(filepath, &st) == 0) {
                        response.operation = OP_ACK;
                        response.error_code = ERR_SUCCESS;
                        sprintf(response.data, "%ld", st.st_size);
                    } else {
                        response.operation = OP_ERROR;
                        response.error_code = ERR_FILE_NOT_FOUND;
                        strcpy(response.data, "0");
                    }
                    send_complete_message(client_sock, &response);
                } else if(strcmp(msg.data, "GET_WORD_COUNT") == 0) {
                    char filepath[MAX_PATH_LENGTH];
                    get_file_path(msg.filename, filepath);

                    Message response;
                    FILE *fp = fopen(filepath, "r");
                    if(fp) {
                        char content[MAX_BUFFER_SIZE] = "";
                        size_t bytes_read = fread(content, 1, MAX_BUFFER_SIZE - 1, fp);
                        content[bytes_read] = '\0';
                        fclose(fp);

                        // Count words (sequences of non-whitespace characters)
                        long word_count = 0;
                        int in_word = 0;
                        for(int i = 0; content[i] != '\0'; i++) {
                            if(content[i] == ' ' || content[i] == '\t' ||
                               content[i] == '\n' || content[i] == '\r') {
                                in_word = 0;
                            } else if(!in_word) {
                                in_word = 1;
                                word_count++;
                            }
                        }

                        response.operation = OP_ACK;
                        response.error_code = ERR_SUCCESS;
                        sprintf(response.data, "%ld", word_count);
                    } else {
                        response.operation = OP_ERROR;
                        response.error_code = ERR_FILE_NOT_FOUND;
                        strcpy(response.data, "0");
                    }
                    send_complete_message(client_sock, &response);
                }
                break;
            default:
                log_message("SS", "Unknown operation: %d", msg.operation);
                break;
        }
    }

    // Client disconnected - release any locks they held
    log_message("SS", "Client disconnected (socket %d)", client_sock);
    release_client_locks(client_sock);

    close(client_sock);
    return NULL;
}

void* start_nm_listener(void *arg) {
    int port = *(int*)arg;

    int server_sock = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in server_addr;
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(port);

    if(bind(server_sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        log_message("SS", "Failed to bind NM listener port %d: %s", port, strerror(errno));
        return NULL;
    }

    listen(server_sock, 50);
    log_message("SS", "NM listener started on port %d", port);

    while(1) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        int *client_sock = malloc(sizeof(int));
        *client_sock = accept(server_sock, (struct sockaddr*)&client_addr, &addr_len);

        if(*client_sock < 0) {
            free(client_sock);
            continue;
        }

        pthread_t thread;
        pthread_create(&thread, NULL, handle_connection, client_sock);
        pthread_detach(thread);
    }

    close(server_sock);
    return NULL;
}

void register_with_nm() {
    sleep(1); // Give NM time to start

    int sock = socket(AF_INET, SOCK_STREAM, 0);
    set_socket_timeout(sock, 10); // 10 second timeout
    struct sockaddr_in nm_addr;
    nm_addr.sin_family = AF_INET;
    nm_addr.sin_port = htons(NM_PORT); // Use constant from common.h
    inet_pton(AF_INET, ss.nm_ip, &nm_addr.sin_addr);

    int retries = 5;
    while(retries > 0) {
        if(connect(sock, (struct sockaddr*)&nm_addr, sizeof(nm_addr)) == 0) {
            break;
        }
        retries--;
        sleep(1);
    }

    if(retries == 0) {
        log_message("SS", "Failed to connect to Name Server at %s:%d", ss.nm_ip, NM_PORT);
        exit(1);
    }

    // Get the actual IP used for this connection
    // Multi-strategy IP detection with priority order:
    // 1. Environment variable override (SS_IP) - highest priority
    // 2. Interface preference (SS_INTERFACE) - if specified
    // 3. getsockname() on connection socket
    // 4. Multi-interface detection using getifaddrs()
    // 5. Fallback to localhost (backwards compatibility)
    
    char actual_ip[INET_ADDRSTRLEN];
    const char *detection_method = "unknown";
    
    // Strategy 1: Check environment variable override (highest priority)
    char *env_ip = getenv("SS_IP");
    if(env_ip && strlen(env_ip) > 0) {
        strncpy(actual_ip, env_ip, sizeof(actual_ip) - 1);
        actual_ip[sizeof(actual_ip) - 1] = '\0';
        detection_method = "SS_IP environment variable";
        
        // Validate the env var IP
        if(!is_valid_ip(actual_ip, ss.nm_ip)) {
            log_message("SS", "WARNING: SS_IP environment variable contains invalid IP: %s, falling back to interface detection", actual_ip);
            env_ip = NULL; // Fall through to other strategies
        } else {
            log_message("SS", "Using IP from SS_IP environment variable: %s", actual_ip);
            goto ip_validated;
        }
    }
    
    if(!env_ip) {
        // Strategy 2: Check for interface preference (SS_INTERFACE env var)
        char *preferred_interface = getenv("SS_INTERFACE");
        char preferred_ip[INET_ADDRSTRLEN] = "";
        
        // Strategy 3: Try getsockname() first
        struct sockaddr_in local_addr;
        socklen_t addr_len = sizeof(local_addr);
        if(getsockname(sock, (struct sockaddr*)&local_addr, &addr_len) == 0) {
            char detected_ip[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &local_addr.sin_addr, detected_ip, sizeof(detected_ip));
            
            // If not localhost, use it
            if(strcmp(detected_ip, "127.0.0.1") != 0 && strcmp(detected_ip, "::1") != 0 && 
               strcmp(detected_ip, "0.0.0.0") != 0) {
                strncpy(actual_ip, detected_ip, sizeof(actual_ip) - 1);
                actual_ip[sizeof(actual_ip) - 1] = '\0';
                detection_method = "getsockname() on connection socket";
                goto ip_validated;
            }
        }
        
        // Strategy 4: Multi-interface detection using getifaddrs()
        struct ifaddrs *ifaddrs_ptr, *ifa;
        if(getifaddrs(&ifaddrs_ptr) == 0) {
            // First pass: Look for preferred interface if specified
            if(preferred_interface && strlen(preferred_interface) > 0) {
                for(ifa = ifaddrs_ptr; ifa != NULL; ifa = ifa->ifa_next) {
                    if(ifa->ifa_addr == NULL) continue;
                    if(ifa->ifa_addr->sa_family != AF_INET) continue;
                    if(strcmp(ifa->ifa_name, preferred_interface) != 0) continue;
                    
                    struct sockaddr_in *sin = (struct sockaddr_in*)ifa->ifa_addr;
                    char if_ip[INET_ADDRSTRLEN];
                    inet_ntop(AF_INET, &sin->sin_addr, if_ip, sizeof(if_ip));
                    
                    // Skip loopback and link-local addresses
                    if(strcmp(if_ip, "127.0.0.1") != 0 && strncmp(if_ip, "169.254.", 8) != 0) {
                        strncpy(preferred_ip, if_ip, sizeof(preferred_ip) - 1);
                        preferred_ip[sizeof(preferred_ip) - 1] = '\0';
                        break;
                    }
                }
            }
            
            // If preferred interface found, use it
            if(preferred_ip[0] != '\0') {
                strncpy(actual_ip, preferred_ip, sizeof(actual_ip) - 1);
                actual_ip[sizeof(actual_ip) - 1] = '\0';
                detection_method = "preferred interface (SS_INTERFACE)";
                freeifaddrs(ifaddrs_ptr);
                goto ip_validated;
            }
            
            // Second pass: Find first non-loopback IPv4 interface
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
                strncpy(actual_ip, if_ip, sizeof(actual_ip) - 1);
                actual_ip[sizeof(actual_ip) - 1] = '\0';
                detection_method = "multi-interface detection (getifaddrs)";
                freeifaddrs(ifaddrs_ptr);
                goto ip_validated;
            }
            freeifaddrs(ifaddrs_ptr);
        }
        
        // Strategy 5: Fallback to localhost (backwards compatibility for single-device setup)
        strncpy(actual_ip, "127.0.0.1", sizeof(actual_ip) - 1);
        actual_ip[sizeof(actual_ip) - 1] = '\0';
        detection_method = "localhost fallback (single-device mode)";
    }
    
ip_validated:
    // Final validation
    if(!is_valid_ip(actual_ip, ss.nm_ip)) {
        log_message("SS", "ERROR: Invalid IP detected after all strategies: %s, using localhost", actual_ip);
        strncpy(actual_ip, "127.0.0.1", sizeof(actual_ip) - 1);
        actual_ip[sizeof(actual_ip) - 1] = '\0';
        detection_method = "localhost (validation failed)";
    }
    
    log_message("SS", "Detected IP: %s (method: %s)", actual_ip, detection_method);

    // Send registration with actual IP and ports
    Message msg;
    msg.operation = OP_REGISTER_SS;
    sprintf(msg.data, "%s %d %d", actual_ip, ss.nm_port, ss.client_port);
    send_complete_message(sock, &msg);

    Message response;
    recv_complete_message(sock, &response);

    // Strategy 2: Name Server sends back the IP it's storing (for verification)
    int ss_index;
    char nm_stored_ip[INET_ADDRSTRLEN];
    if(sscanf(response.data, "%d %s", &ss_index, nm_stored_ip) == 2) {
        log_message("SS", "Registered with Name Server successfully. SS index: %d, NM stored IP: %s (we reported: %s)",
                    ss_index, nm_stored_ip, actual_ip);
        // Note: We could update our understanding here, but for now we trust NM's IP
    } else {
        log_message("SS", "Registered with Name Server successfully with IP: %s", actual_ip);
    }

    // Scan storage directory for existing files
    DIR *dir = opendir(STORAGE_DIR);
    if(dir) {
        struct dirent *entry;
        int file_count = 0;

        log_message("SS", "Scanning storage directory for existing files...");

        while((entry = readdir(dir)) != NULL) {
            // Skip . and .. and .undo files
            if(entry->d_name[0] == '.' || strstr(entry->d_name, ".undo")) {
                continue;
            }

            // Check if it's a regular file
            char filepath[MAX_PATH_LENGTH];
            sprintf(filepath, "%s/%s", STORAGE_DIR, entry->d_name);

            struct stat st;
            if(stat(filepath, &st) == 0 && S_ISREG(st.st_mode)) {
                // Report this file to Name Server
                Message file_msg;
                file_msg.operation = OP_CREATE; // Use CREATE to register existing file
                strcpy(file_msg.filename, entry->d_name);
                strcpy(file_msg.username, "system"); // System user for existing files
                sprintf(file_msg.data, "EXISTING_FILE %ld", st.st_size);

                send_complete_message(sock, &file_msg);
                recv_complete_message(sock, &response);

                if(response.error_code == ERR_SUCCESS || response.error_code == ERR_FILE_EXISTS) {
                    file_count++;
                    log_message("SS", "Reported existing file: %s (%ld bytes)",
                                entry->d_name, st.st_size);
                }
            }
        }

        closedir(dir);
        log_message("SS", "Reported %d existing files to Name Server", file_count);
    }

    close(sock);
}

int main(int argc, char *argv[]) {
    if(argc != 4) {
        printf("Usage: %s <nm_port> <client_port> <nm_ip>\n", argv[0]);
        return 1;
    }

    int nm_port = atoi(argv[1]);
    int client_port = atoi(argv[2]);
    char *nm_ip = argv[3];

    printf("Starting Storage Server (NM:%d, Client:%d)...\n",
           nm_port, client_port);

    init_logging("SS");
    init_storage_server(nm_port, client_port, nm_ip);

    // Start NM listener thread
    pthread_t nm_thread;
    int *nm_port_ptr = malloc(sizeof(int));
    *nm_port_ptr = nm_port;
    pthread_create(&nm_thread, NULL, start_nm_listener, nm_port_ptr);
    pthread_detach(nm_thread);

    // Register with NM
    register_with_nm();

    // Start client listener on main thread
    int server_sock = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(server_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in server_addr;
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY;
    server_addr.sin_port = htons(client_port);

    if(bind(server_sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        log_message("SS", "Failed to bind client port %d: %s", client_port, strerror(errno));
        return 1;
    }

    listen(server_sock, 50);

    log_message("SS", "Storage Server started successfully on port %d", client_port);
    while(1) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);
        int *client_sock = malloc(sizeof(int));
        *client_sock = accept(server_sock, (struct sockaddr*)&client_addr, &addr_len);

        if(*client_sock < 0) {
            free(client_sock);
            continue;
        }

        pthread_t thread;
        pthread_create(&thread, NULL, handle_connection, client_sock);
        pthread_detach(thread);
    }

    close(server_sock);
    return 0;
}
