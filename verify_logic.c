#include <stdio.h>
#include <string.h>

int count_words(const char *content) {
    int count = 0;
    int in_word = 0;
    for(int i = 0; content[i] != '\0'; i++) {
        if(content[i] != ' ' && content[i] != '\t' && content[i] != '\n' && content[i] != '\r') {
            if(!in_word) {
                count++;
                in_word = 1;
            }
        } else {
            in_word = 0;
        }
    }
    return count;
}

int main() {
    char words[10][128] = {0};
    int word_count = 4;
    
    // Initial: Im just a mouse.
    strcpy(words[0], "Im");
    strcpy(words[1], "just");
    strcpy(words[2], "a");
    strcpy(words[3], "mouse.");
    
    printf("Step 1: Initial state\n");
    for(int i = 0; i < word_count; i++) printf("[%d]=%s ", i, words[i]);
    printf("\n\n");
    
    // Insert at index 3: "deeply mistaken hollow lil gei-fwen"
    const char *content1 = "deeply mistaken hollow lil gei-fwen";
    int words1 = count_words(content1);
    printf("Step 2: Insert '%s' at index 3\n", content1);
    printf("Word count in content: %d\n", words1);
    
    // Shift words from index 3 onwards by words1 positions
    for(int i = word_count - 1; i >= 3; i--) {
        strcpy(words[i + words1], words[i]);
        words[i][0] = '\0';
    }
    strcpy(words[3], content1);
    // Mark gaps
    for(int i = 4; i < 3 + words1; i++) {
        words[i][0] = '\0';
    }
    word_count = word_count + words1;
    
    printf("After insert: ");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
        else printf("[%d]=<gap> ", i);
    }
    printf("\n");
    printf("mouse. should be at index %d\n\n", 3 + words1);
    
    // Insert at index 6: "pocket-sized"
    const char *content2 = "pocket-sized";
    int words2 = count_words(content2);
    printf("Step 3: Insert '%s' at index 6\n", content2);
    printf("Word count in content: %d\n", words2);
    
    if(6 < word_count) {
        // Shift words from index 6 onwards (but index 6 is a gap, so shift from 8)
        // Actually, we need to shift all non-empty words from 6 onwards
        // But index 6 is empty, so we can just insert there
        // Wait, the logic says to shift words from word_idx onwards
        // So we shift words[8] (mouse.) to words[9]
        for(int i = word_count - 1; i >= 6; i--) {
            if(strlen(words[i]) > 0) {
                strcpy(words[i + words2], words[i]);
                words[i][0] = '\0';
            }
        }
        strcpy(words[6], content2);
        word_count = word_count + words2;
    } else {
        strcpy(words[6], content2);
        word_count = 7;
    }
    
    printf("After insert: ");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
        else printf("[%d]=<gap> ", i);
    }
    printf("\n\n");
    
    // Rebuild sentence
    char sentence[512] = "";
    int first = 1;
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) {
            if(!first) strcat(sentence, " ");
            strcat(sentence, words[i]);
            first = 0;
        }
    }
    
    printf("Rebuilt sentence: '%s'\n", sentence);
    printf("Expected: 'Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse.'\n");
    printf("Match: %s\n", strcmp(sentence, "Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse.") == 0 ? "YES" : "NO");
    
    return 0;
}
