#include <stdio.h>
#include <string.h>

int main() {
    char words[10][128] = {0};
    int word_count = 7;
    
    strcpy(words[0], "Im");
    strcpy(words[1], "just");
    strcpy(words[2], "a");
    strcpy(words[3], "deeply mistaken hollow lil gei-fwen");
    strcpy(words[4], "mouse.");
    strcpy(words[6], "pocket-sized");
    
    // Simulate rebuild logic
    char sentence[512] = "";
    int first_word = 1;
    for(int i = 0; i < word_count; i++) {
        if(strlen(words[i]) > 0) {
            if(!first_word) {
                strcat(sentence, " ");
                printf("Adding space before word[%d]\n", i);
            }
            strcat(sentence, words[i]);
            printf("Added word[%d]='%s', sentence so far: '%s'\n", i, words[i], sentence);
            first_word = 0;
        } else {
            printf("Skipping empty word[%d]\n", i);
        }
    }
    
    printf("\nFinal: '%s'\n", sentence);
    printf("Expected: 'Im just a deeply mistaken hollow lil gei-fwen mouse. pocket-sized'\n");
    
    return 0;
}
