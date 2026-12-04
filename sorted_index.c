// ADVANCED FEATURE: sorted array index with binary search (Zoyal Ahmed Khan)
#include <stdlib.h>
#include <string.h>
#include "common.h"


static int compare_pairs(const void *a, const void *b) { //sorting alphabetically by word, then by doc
    const Pair *x = a;
    const Pair *y = b;
    int c = strcmp((*x).word, (*y).word);
    if (c != 0) {
        return c;
    }
    return ((*x).doc > (*y).doc) - ((*x).doc < (*y).doc);
}

int sorted_build(SortedIndex *s, const char *const *words, const int *doc_ids, long n_tokens) { // builds a sorted index from a list of words and their document IDs
    (*s).terms = NULL;  
    (*s).num_terms = 0;
    (*s).postings = NULL;  
    (*s).num_postings = 0;
    (*s).pool = NULL;   
    (*s).pool_size = 0;
    if (n_tokens <= 0) {
        return 0;
    }
    Pair *pairs = malloc(n_tokens * sizeof(Pair));
    if (pairs == NULL) {
        return -1;
    }
    for (long i = 0; i < n_tokens; i++) {
        pairs[i].word = words[i];
        pairs[i].doc = doc_ids[i];
    }
    qsort(pairs, n_tokens, sizeof(Pair), compare_pairs);

    long terms = 0; // counting distinct terms
    long posts = 0; // and postings
    size_t pool_bytes = 0;
    for (long i = 0; i < n_tokens; i++) {
        int new_word = (i == 0) || strcmp(pairs[i].word, pairs[i - 1].word) != 0;
        int new_post = new_word || pairs[i].doc != pairs[i - 1].doc;
        if (new_word) { 
            terms++;
            pool_bytes += strlen(pairs[i].word) + 1; 
        }
        if (new_post) {
            posts++;
        }
    }

    (*s).terms = malloc(terms * sizeof(SortedTerm));
    (*s).postings = malloc(posts * sizeof(SortedPosting));
    (*s).pool = malloc(pool_bytes);
    if ((*s).terms == NULL || (*s).postings == NULL || (*s).pool == NULL) {
        sorted_free(s);
        free(pairs);
        return -1;
    }
    (*s).num_terms = (int)terms;
    (*s).num_postings = (int)posts;
    (*s).pool_size = pool_bytes;

    int t = -1, p = -1; // index of the current term/posting 
    char *pool_pos = (*s).pool; // where to copy the next word into the pool
    for (long i = 0; i < n_tokens; i++) {
        int new_word = (i == 0) || strcmp(pairs[i].word, pairs[i - 1].word) != 0;
        int new_post = new_word || pairs[i].doc != pairs[i - 1].doc;

        if (new_word) {
            t++;
            size_t len = strlen(pairs[i].word) + 1;
            memcpy(pool_pos, pairs[i].word, len);
            (*s).terms[t].text = pool_pos;
            (*s).terms[t].doc_count = 0;
            (*s).terms[t].first = p + 1;        
            pool_pos += len;
        }
        if (new_post) {
            p++;
            (*s).postings[p].doc_id = pairs[i].doc;
            (*s).postings[p].freq = 0;
            (*s).terms[t].doc_count++;
        }
        (*s).postings[p].freq++;                   
    }
    free(pairs);
    return 0;
}

const SortedTerm *sorted_lookup(const SortedIndex *s, const char *word) { // binary search for a term in the index
    int low = 0;
    int high = (*s).num_terms - 1;
    while (low <= high) {
        int mid = low + (high - low) / 2;         
        int cmp = strcmp(word, (*s).terms[mid].text);
        if (cmp == 0) {
            return &(*s).terms[mid]; // found
        }
        if (cmp < 0){
            high = mid - 1; // word is in first half
        } else {
            low = mid + 1; // word is in second half
        }
    }
    return NULL; // not found
}

void sorted_free(SortedIndex *s) { //freeing the memory allocated for the sorted index
    free((*s).terms);
    free((*s).postings);
    free((*s).pool);
    (*s).terms = NULL;     
    (*s).num_terms = 0;
    (*s).postings = NULL;  
    (*s).num_postings = 0;
    (*s).pool = NULL;      
    (*s).pool_size = 0;
}

size_t sorted_memory_bytes(const SortedIndex *s) { // approx memory used by the sorted index structs
    return ((size_t)(*s).num_terms * sizeof(SortedTerm) + (size_t)(*s).num_postings * sizeof(SortedPosting) + (*s).pool_size);
}

size_t hash_index_memory_bytes(const Index *idx) { // approx memory used by the hash index structs 
    size_t bytes = NUM_BUCKETS * sizeof(Term *);
    for (int b = 0; b < NUM_BUCKETS; b++){
        for (Term *t = (*idx).buckets[b]; t != NULL; t = (*t).next){
            bytes += sizeof(Term) + strlen((*t).text) + 1;
        }
    }
    bytes += (size_t)(*idx).posting_count * sizeof(Posting);
    return bytes;
}
