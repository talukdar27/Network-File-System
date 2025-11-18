#include <stdio.h>
#include <string.h>

int main() {
    char words[10][128] = {0};
    int word_count = 7;
    
    // After both insertions
    strcpy(words[0], "Im");
    strcpy(words[1], "just");
    strcpy(words[2], "a");
    strcpy(words[3], "deeply mistaken hollow lil gei-fwen");
    strcpy(words[4], "mouse.");
    // words[5] is empty (gap)
    strcpy(words[6], "pocket-sized");
    
    printf("Word array: ");
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) printf("[%d]=%s ", i, words[i]);
        else printf("[%d]=<empty> ", i);
    }
    printf("\n\n");
    
    // Rebuild sentence (skip empty words)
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
    printf("Expected: 'Im just a deeply mistaken hollow lil gei-fwen mouse. pocket-sized'\n");
    printf("Match: %s\n", strcmp(sentence, "Im just a deeply mistaken hollow lil gei-fwen mouse. pocket-sized") == 0 ? "YES" : "NO");
    
    return 0;
}
