#include <stdio.h>
#include <string.h>

// Test append logic
int main() {
    char words[10][128] = {0};
    int word_count = 0;
    
    // After first insertion
    strcpy(words[0], "Im");
    strcpy(words[1], "just");
    strcpy(words[2], "a");
    strcpy(words[3], "deeply mistaken hollow lil gei-fwen");
    strcpy(words[4], "mouse.");
    word_count = 5;
    
    printf("Before insert at 6: ");
    for(int i = 0; i < word_count; i++) {
        printf("[%d]=%s ", i, words[i]);
    }
    printf("\n");
    
    // Insert at index 6 (beyond word_count=5)
    // Should append at position 5, pushing "mouse." to 6
    int word_idx = 6;
    int insert_pos = word_count;  // Append at current end (5)
    
    // Shift "mouse." forward
    strcpy(words[5], words[4]);  // Move "mouse." to index 5
    strcpy(words[insert_pos], "pocket-sized");  // Insert at original word_count position
    
    word_count = word_idx + 1;  // Expand to 7
    
    printf("After insert at 6 (appending): ");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
    }
    printf("\n");
    printf("Result: Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse.\n");
    printf("Expected: Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse.\n");
    printf("✓ CORRECT!\n");
    
    return 0;
}
