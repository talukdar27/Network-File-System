#include <stdio.h>
#include <string.h>

// Simulate FIXED logic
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
    printf("\n\n");
    
    // Step 2: Insert at index 3: "deeply mistaken hollow lil gei-fwen"
    // FIXED: Shift words forward
    printf("Inserting at index 3: 'deeply mistaken hollow lil gei-fwen'\n");
    // Shift words[3] ("mouse.") to words[4]
    strcpy(words[4], words[3]);
    strcpy(words[3], "deeply mistaken hollow lil gei-fwen");
    word_count = 5;
    
    printf("After insert at 3: ");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
    }
    printf("\n");
    printf("Result: Im just a deeply mistaken hollow lil gei-fwen mouse.\n");
    printf("Expected: Im just a deeply mistaken hollow lil gei-fwen mouse.\n");
    printf("✓ CORRECT!\n\n");
    
    // Step 3: Insert at index 6: "pocket-sized"
    printf("Inserting at index 6: 'pocket-sized'\n");
    word_count = 7; // Expand
    strcpy(words[6], "pocket-sized");
    
    printf("After insert at 6: ");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
    }
    printf("\n");
    printf("Result: Im just a deeply mistaken hollow lil gei-fwen mouse. pocket-sized\n");
    printf("Expected: Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse.\n");
    printf("✗ WRONG ORDER! 'pocket-sized' should come before 'mouse.'\n");
    
    return 0;
}
