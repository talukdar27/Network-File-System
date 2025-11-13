#include "common.h"

#define STORAGE_DIR "./storage"
#define UNDO_SUFFIX ".undo"

typedef struct {
    char filename[MAX_FILENAME];
    int sentence_num;
    pthread_mutex_t lock;
    int client_sock;        // Track which client holds the lock
    time_t lock_time;       // When lock was acquired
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

void init_storage_server(int nm_port, int client_port, const char *nm_ip) {
    ss.nm_port = nm_port;
    ss.client_port = client_port;
    strcpy(ss.nm_ip, nm_ip);
    ss.lock_count = 0;
    pthread_mutex_init(&ss.global_lock, NULL);

    // Create storage directory if not exists
    mkdir(STORAGE_DIR, 0777);

    log_message("SS", "Storage Server initialized (NM:%d, Client:%d)",
                nm_port, client_port);
}

char* get_file_path(const char *filename, char *buffer) {
    sprintf(buffer, "%s/%s", STORAGE_DIR, filename);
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

void handle_create(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    get_file_path(msg->filename, filepath);

    Message response;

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

    send(client_sock, &response, sizeof(Message), 0);
}

void handle_read(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    get_file_path(msg->filename, filepath);

    Message response;

    FILE *fp = fopen(filepath, "r");
    if(!fp) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        send(client_sock, &response, sizeof(Message), 0);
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
    strncpy(response.data, content, MAX_BUFFER_SIZE - 1);
    send(client_sock, &response, sizeof(Message), 0);

    log_message("SS", "File read: %s", msg->filename);
}

void split_into_sentences(const char *content, char sentences[][MAX_SENTENCE_LENGTH], int *count) {
    *count = 0;
    int sent_idx = 0;
    int char_idx = 0;

    for(int i = 0; content[i] != '\0'; i++) {
        sentences[sent_idx][char_idx++] = content[i];

        if(content[i] == '.' || content[i] == '!' || content[i] == '?') {
            sentences[sent_idx][char_idx] = '\0';
            sent_idx++;
            char_idx = 0;

            if(sent_idx >= MAX_FILES) break;
        }
    }

    if(char_idx > 0 && sent_idx < MAX_FILES) {
        sentences[sent_idx][char_idx] = '\0';
        sent_idx++;
    }

    *count = sent_idx;
}

void handle_write(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    get_file_path(msg->filename, filepath);

    Message response;

    // Lock the sentence
    pthread_mutex_t *lock = get_sentence_lock(msg->filename, msg->sentence_num, client_sock);

    if(!lock) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "Lock limit exceeded");
        send(client_sock, &response, sizeof(Message), 0);
        return;
    }

    if(pthread_mutex_trylock(lock) != 0) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SENTENCE_LOCKED;
        strcpy(response.data, "Sentence is locked for editing");
        send(client_sock, &response, sizeof(Message), 0);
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
    char sentences[MAX_FILES][MAX_SENTENCE_LENGTH];
    int sentence_count;
    split_into_sentences(content, sentences, &sentence_count);

    if(msg->sentence_num > sentence_count) {
        response.operation = OP_ERROR;
        response.error_code = ERR_INDEX_OUT_OF_RANGE;
        strcpy(response.data, "Sentence index out of range");
        send(client_sock, &response, sizeof(Message), 0);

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

    // If writing to a new sentence at the end
    if(msg->sentence_num == sentence_count) {
        sentences[sentence_count][0] = '\0';
        sentence_count++;
    }

    // Clear the sentence we're editing
    sentences[msg->sentence_num][0] = '\0';

    // Send ACK and wait for word updates
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, "Write session started. Send words or ETIRW to finish.");
    send(client_sock, &response, sizeof(Message), 0);

    log_message("SS", "Write session started for %s sentence %d", msg->filename, msg->sentence_num);

    // Build the sentence word by word
    char words[100][MAX_WORD_LENGTH];
    int word_count = 0;
    int new_sentences_created = 0;

    // Receive word updates until ETIRW
    while(1) {
        Message update;
        int bytes = recv(client_sock, &update, sizeof(Message), 0);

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
        if(strcasecmp(update.data, "ETIRW") == 0) {
            log_message("SS", "Received ETIRW command, finalizing write");
            break;
        }

        // Parse word update: "word_index content"
        int word_idx;
        char word_content[MAX_WORD_LENGTH];
        if(sscanf(update.data, "%d %s", &word_idx, word_content) != 2) {
            response.operation = OP_ERROR;
            response.error_code = ERR_INVALID_OPERATION;
            strcpy(response.data, "Invalid format. Use: <index> <word>");
            send(client_sock, &response, sizeof(Message), 0);
            continue;
        }

        // Check for sequential indexing
        if(word_idx != word_count) {
            response.operation = OP_ERROR;
            response.error_code = ERR_INDEX_OUT_OF_RANGE;
            sprintf(response.data, "Expected index %d, got %d", word_count, word_idx);
            send(client_sock, &response, sizeof(Message), 0);
            continue;
        }

        if(word_count >= 100) {
            response.operation = OP_ERROR;
            response.error_code = ERR_SERVER_ERROR;
            strcpy(response.data, "Too many words in sentence");
            send(client_sock, &response, sizeof(Message), 0);
            continue;
        }

        // Add word to array
        strcpy(words[word_count++], word_content);

        // Check if this word contains a sentence delimiter
        int has_delimiter = 0;
        for(int i = 0; word_content[i] != '\0'; i++) {
            if(word_content[i] == '.' || word_content[i] == '!' || word_content[i] == '?') {
                has_delimiter = 1;
                break;
            }
        }

        response.operation = OP_ACK;
        response.error_code = ERR_SUCCESS;

        if(has_delimiter) {
            sprintf(response.data, "ACK - Delimiter detected. New sentence will be created.");
            new_sentences_created = 1;
        } else {
            strcpy(response.data, "ACK");
        }

        send(client_sock, &response, sizeof(Message), 0);
    }

    // Rebuild the sentence from words
    sentences[msg->sentence_num][0] = '\0';
    for(int i = 0; i < word_count; i++) {
        if(i > 0) strcat(sentences[msg->sentence_num], " ");
        strcat(sentences[msg->sentence_num], words[i]);
    }

    log_message("SS", "Built sentence: '%s'", sentences[msg->sentence_num]);

    // Check for sentence delimiters in the content
    char temp_sentences[MAX_FILES][MAX_SENTENCE_LENGTH];
    int temp_count;
    split_into_sentences(sentences[msg->sentence_num], temp_sentences, &temp_count);

    if(temp_count > 1) {
        log_message("SS", "Delimiter detected: splitting into %d sentences", temp_count);

        // New sentences created - need to reorganize
        // Make room for new sentences by shifting existing ones
        int sentences_to_add = temp_count - 1;

        // Shift sentences after the current one forward
        for(int i = sentence_count - 1; i > msg->sentence_num; i--) {
            if(i + sentences_to_add < MAX_FILES) {
                strcpy(sentences[i + sentences_to_add], sentences[i]);
            }
        }

        // Insert new sentences
        for(int i = 0; i < temp_count && msg->sentence_num + i < MAX_FILES; i++) {
            strcpy(sentences[msg->sentence_num + i], temp_sentences[i]);
            log_message("SS", "  Sentence %d: '%s'", msg->sentence_num + i, temp_sentences[i]);
        }

        sentence_count += sentences_to_add;
        log_message("SS", "Total sentences after split: %d", sentence_count);
    }

    // Write back to file and calculate size
    long file_size = 0;
    fp = fopen(filepath, "w");
    if(fp) {
        for(int i = 0; i < sentence_count; i++) {
            fprintf(fp, "%s", sentences[i]);
            file_size += strlen(sentences[i]);
            if(i < sentence_count - 1) {
                fprintf(fp, " ");
                file_size += 1;
            }
        }
        fclose(fp);
    }

    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;

    if(temp_count > 1) {
        sprintf(response.data, "Write Successful! Created %d sentences from delimiters.", temp_count);
    } else {
        strcpy(response.data, "Write Successful!");
    }

    send(client_sock, &response, sizeof(Message), 0);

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

    log_message("SS", "File written: %s (sentence %d, %d words, %ld bytes, %d total sentences)",
                msg->filename, msg->sentence_num, word_count, file_size, sentence_count);
}

void handle_delete(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    get_file_path(msg->filename, filepath);

    Message response;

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

    send(client_sock, &response, sizeof(Message), 0);
}

void handle_stream(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    get_file_path(msg->filename, filepath);

    FILE *fp = fopen(filepath, "r");
    if(!fp) {
        Message response;
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        send(client_sock, &response, sizeof(Message), 0);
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
            response.operation = OP_ACK;
            response.error_code = ERR_SUCCESS;
            strncpy(response.data, word, MAX_BUFFER_SIZE - 1);

            if(send(client_sock, &response, sizeof(Message), 0) <= 0) {
                log_message("SS", "Stream interrupted for %s", msg->filename);
                return;
            }

            // 0.1 second delay AFTER sending each word
            usleep(100000);
        }
    }

    // Send end marker
    Message response;
    response.operation = OP_ACK;
    response.error_code = ERR_SUCCESS;
    strcpy(response.data, "STREAM_END");
    send(client_sock, &response, sizeof(Message), 0);

    log_message("SS", "File streamed: %s", msg->filename);
}

void handle_undo(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    char undo_path[MAX_PATH_LENGTH];
    get_file_path(msg->filename, filepath);
    sprintf(undo_path, "%s%s", filepath, UNDO_SUFFIX);

    Message response;

    FILE *fp = fopen(undo_path, "r");
    if(!fp) {
        response.operation = OP_ERROR;
        response.error_code = ERR_SERVER_ERROR;
        strcpy(response.data, "No undo history available");
        send(client_sock, &response, sizeof(Message), 0);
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

    send(client_sock, &response, sizeof(Message), 0);
}

void handle_exec_request(int client_sock, Message *msg) {
    char filepath[MAX_PATH_LENGTH];
    get_file_path(msg->filename, filepath);

    Message response;

    FILE *fp = fopen(filepath, "r");
    if(!fp) {
        response.operation = OP_ERROR;
        response.error_code = ERR_FILE_NOT_FOUND;
        send(client_sock, &response, sizeof(Message), 0);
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
    send(client_sock, &response, sizeof(Message), 0);

    log_message("SS", "File sent for execution: %s", msg->filename);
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

    while(recv(client_sock, &msg, sizeof(Message), 0) > 0) {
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
                    send(client_sock, &response, sizeof(Message), 0);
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
                    send(client_sock, &response, sizeof(Message), 0);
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
    struct sockaddr_in nm_addr;
    nm_addr.sin_family = AF_INET;
    nm_addr.sin_port = htons(8080); // NM port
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
        log_message("SS", "Failed to connect to Name Server at %s:8080", ss.nm_ip);
        exit(1);
    }

    // Send registration with IP and ports
    Message msg;
    msg.operation = OP_REGISTER_SS;
    sprintf(msg.data, "127.0.0.1 %d %d", ss.nm_port, ss.client_port);
    send(sock, &msg, sizeof(Message), 0);

    Message response;
    recv(sock, &response, sizeof(Message), 0);

    log_message("SS", "Registered with Name Server successfully");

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

                send(sock, &file_msg, sizeof(Message), 0);
                recv(sock, &response, sizeof(Message), 0);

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
