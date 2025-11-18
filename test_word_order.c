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
    printf("Inserting at index 3: 'deeply mistaken hollow lil gei-fwen'\n");
    // Shift "mouse." from 3 to 4
    strcpy(words[4], words[3]);
    strcpy(words[3], "deeply mistaken hollow lil gei-fwen");
    word_count = 5;
    
    printf("After insert at 3: ");
    for(int i = 0; i < word_count; i++) printf("[%d]=%s ", i, words[i]);
    printf("\n");
    printf("Expected: mouse. should be at index 8, not 4!\n\n");
    
    // According to test case comment: "mouse." should be at index 8
    // So maybe "deeply mistaken hollow lil gei-fwen" takes multiple indices?
    // Or maybe we need to count words within the content?
    
    return 0;
}
