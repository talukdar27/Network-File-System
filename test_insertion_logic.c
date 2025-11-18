#include <stdio.h>
#include <string.h>

// Simulate our current logic
int main() {
    char words[10][128] = {0};
    int word_count = 0;
    
    // Step 1: Parse "Im just a mouse."
    strcpy(words[0], "Im");
    strcpy(words[1], "just");
    strcpy(words[2], "a");
    strcpy(words[3], "mouse.");
    word_count = 4;
    
    printf("Initial: ");
    for(int i = 0; i < word_count; i++) {
        printf("[%d]=%s ", i, words[i]);
    }
    printf("\n");
    
    // Step 2: Insert at index 3: "deeply mistaken hollow lil gei-fwen"
    // Current code: REPLACES words[3]
    strcpy(words[3], "deeply mistaken hollow lil gei-fwen");
    printf("After insert at 3: ");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
    }
    printf("\n");
    printf("Result: Im just a deeply mistaken hollow lil gei-fwen\n");
    printf("Expected: Im just a deeply mistaken hollow lil gei-fwen mouse.\n");
    printf("PROBLEM: Lost 'mouse.'!\n\n");
    
    // Step 3: Insert at index 6: "pocket-sized"
    word_count = 7; // Expand
    strcpy(words[6], "pocket-sized");
    printf("After insert at 6: ");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
    }
    printf("\n");
    printf("Result: Im just a deeply mistaken hollow lil gei-fwen pocket-sized\n");
    printf("Expected: Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse.\n");
    printf("PROBLEM: Still missing 'mouse.'!\n");
    
    return 0;
}
