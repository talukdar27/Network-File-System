#include <stdio.h>
#include <string.h>

int main() {
    char words[10][128] = {0};
    int word_count = 9;
    
    // After first insertion: gaps at 4,5,6,7, mouse. at 8
    strcpy(words[0], "Im");
    strcpy(words[1], "just");
    strcpy(words[2], "a");
    strcpy(words[3], "deeply mistaken hollow lil gei-fwen");
    // words[4-7] are empty (gaps)
    strcpy(words[8], "mouse.");
    
    printf("Before inserting at index 6:\n");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
        else printf("[%d]=<gap> ", i);
    }
    printf("\n\n");
    
    // Insert at index 6: "pocket-sized"
    int word_idx = 6;
    int shift_amount = 1;
    
    // Current code shifts ALL words from word_idx onwards
    for(int i = word_count - 1; i >= word_idx; i--) {
        int new_pos = i + shift_amount;
        if(new_pos < 10 && i < 10) {
            strncpy(words[new_pos], words[i], 127);
            words[new_pos][127] = '\0';
        }
    }
    strcpy(words[word_idx], "pocket-sized");
    word_count = word_count + shift_amount;
    
    printf("After inserting 'pocket-sized' at index 6:\n");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
        else printf("[%d]=<gap> ", i);
    }
    printf("\n\n");
    
    // Rebuild
    char sentence[512] = "";
    int first = 1;
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) {
            if(!first) strcat(sentence, " ");
            strcat(sentence, words[i]);
            first = 0;
        }
    }
    
    printf("Rebuilt: '%s'\n", sentence);
    printf("Expected: 'Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse.'\n");
    printf("Match: %s\n", strcmp(sentence, "Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse.") == 0 ? "YES ✓" : "NO ✗");
    
    return 0;
}
