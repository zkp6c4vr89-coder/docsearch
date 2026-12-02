#include <string.h>
#include "common.h"

// splits the phrase into clean words, in order, repeats kept.
// returns the number of words, or -1 if there are more than max
static int phrase_words(const char *phrase, char words[][MAX_WORD_LEN], int max)
{
    const char *p = phrase;
    char word[MAX_WORD_LEN];
    int n = 0;

    while (next_token(&p, word)) {
        if (n == max) {
            return -1;
        }
        strcpy(words[n], word);
        n++;
    }
    return n;
}

// counts how many times words[0..n-1] appear side by side, in order, in the file
int phrase_count_in_file(const char *path, char words[][MAX_WORD_LEN], int n)
{
    char *text = read_whole_file(path, NULL);
    if (text == NULL) {
        return 0;
    }

    // the last n words read, stored in a ring: word number k goes in slot k % n
    char window[MAX_PHRASE_WORDS][MAX_WORD_LEN];
    const char *p = text;
    char word[MAX_WORD_LEN];
    long k = 0;
    int found = 0;

    while (next_token(&p, word)) {
        strcpy(window[k % n], word);
        k++;

        if (k >= n) {
            // compare the last n words with the phrase, oldest first
            int match = 1;
            for (int j = 0; j < n; j++) {
                if (strcmp(window[(k - n + j) % n], words[j]) != 0) {
                    match = 0;
                    break;
                }
            }
            if (match) {
                found++;
            }
        }
    }

    free(text);
    return found;
}

// finds documents containing the phrase. scores[d] = how many times it appears
// in document d (scores must have room for idx->num_docs entries).
// *out_checked = how many files had to be read.
// returns the number of matching documents, or -1 if the phrase has fewer
// than 2 or more than MAX_PHRASE_WORDS words.
int phrase_search(const Index *idx, const char *phrase, int *scores, int *out_checked)
{
    char words[MAX_PHRASE_WORDS][MAX_WORD_LEN];
    int n = phrase_words(phrase, words, MAX_PHRASE_WORDS);

    for (int d = 0; d < idx->num_docs; d++) {
        scores[d] = 0;
    }
    if (out_checked != NULL) {
        *out_checked = 0;
    }
    if (n < 2) {
        return -1;
    }

    // stage 1: count how many of the phrase's distinct words each document has
    int *hits = calloc((size_t)idx->num_docs, sizeof(int));
    if (hits == NULL) {
        fprintf(stderr, "Error: out of memory for phrase search\n");
        return -1;
    }

    int distinct = 0;
    for (int i = 0; i < n; i++) {
        int seen = 0;
        for (int j = 0; j < i; j++) {
            if (strcmp(words[i], words[j]) == 0) {
                seen = 1;
                break;
            }
        }
        if (seen) {
            continue;
        }
        distinct++;

        Term *t = index_lookup(idx, words[i]);
        if (t == NULL) {
            free(hits);      // one word is in no document, so the phrase can't be anywhere
            return 0;
        }
        for (Posting *p = t->first; p != NULL; p = p->next) {
            hits[p->doc_id]++;
        }
    }

    // stage 2: read only documents that have every word
    int matched = 0;
    int checked = 0;
    for (int d = 0; d < idx->num_docs; d++) {
        if (hits[d] == distinct) {
            checked++;
            scores[d] = phrase_count_in_file(idx->docs[d].path, words, n);
            if (scores[d] > 0) {
                matched++;
            }
        }
    }

    free(hits);
    if (out_checked != NULL) {
        *out_checked = checked;
    }
    return matched;
}
