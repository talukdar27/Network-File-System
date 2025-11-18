#include <stdio.h>
#include <string.h>

int main() {
    char words[10][128] = {0};
    int word_count = 4;
    
    // Initial: Im just a mouse.
    strcpy(words[0], "Im");
    strcpy(words[1], "just");
    strcpy(words[2], "a");
    strcpy(words[3], "mouse.");
    
    printf("Initial: ");
    for(int i = 0; i < word_count; i++) printf("[%d]=%s ", i, words[i]);
    printf("\n\n");
    
    // Insert at index 3: "deeply mistaken hollow lil gei-fwen"
    // Current logic: shifts "mouse." from 3 to 4
    printf("Inserting at index 3: 'deeply mistaken hollow lil gei-fwen'\n");
    strcpy(words[4], words[3]);  // Shift mouse. to 4
    strcpy(words[3], "deeply mistaken hollow lil gei-fwen");
    word_count = 5;
    
    printf("After insert at 3: ");
    for(int i = 0; i < word_count; i++) printf("[%d]=%s ", i, words[i]);
    printf("\n");
    printf("mouse. is at index 4\n\n");
    
    // Test case comment says: "mouse." moves to index 8
    // This suggests "deeply mistaken hollow lil gei-fwen" should occupy indices 3-7?
    // But we're storing it as ONE word entry at index 3
    
    // Maybe the semantics are: insert BEFORE the word at index 3, not REPLACE?
    // Or maybe we need to count words within the content?
    
    printf("Expected: mouse. should be at index 8\n");
    printf("This suggests 'deeply mistaken hollow lil gei-fwen' occupies 5 word positions\n");
    printf("But we store it as a single word entry\n\n");
    
    // Insert at index 6: "pocket-sized"
    printf("Inserting at index 6: 'pocket-sized'\n");
    // If mouse. is at 4, inserting at 6 should place pocket-sized AFTER mouse.
    // But expected output shows pocket-sized BEFORE mouse.
    
    printf("If mouse. is at 4 and we insert at 6:\n");
    strcpy(words[6], "pocket-sized");
    word_count = 7;
    printf("After insert at 6: ");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
    }
    printf("\n");
    printf("Order: Im just a deeply... mouse. pocket-sized\n");
    printf("Expected: Im just a deeply... pocket-sized mouse.\n");
    printf("PROBLEM: Order is reversed!\n");
    
    return 0;
}
