#include <stdio.h>
#include <string.h>

int count_words_in_content(const char *content) {
    int count = 0;
    int len = strlen(content);
    int in_word = 0;
    
    for(int i = 0; i < len; i++) {
        if(content[i] != ' ' && content[i] != '\t' && content[i] != '\n') {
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
    const char *content1 = "deeply mistaken hollow lil gei-fwen";
    const char *content2 = "pocket-sized";
    
    int words1 = count_words_in_content(content1);
    int words2 = count_words_in_content(content2);
    
    printf("Content 1: '%s'\n", content1);
    printf("Word count: %d\n", words1);
    printf("\nContent 2: '%s'\n", content2);
    printf("Word count: %d\n", words2);
    
    printf("\nIf content1 occupies %d word positions:\n", words1);
    printf("After inserting at index 3, 'mouse.' should move to index %d\n", 3 + words1);
    printf("Then inserting 'pocket-sized' at index 6 should place it BEFORE 'mouse.'\n");
    
    return 0;
}
