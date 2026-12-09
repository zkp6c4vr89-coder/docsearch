#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"

//auxiliary function: define the rules for discharging pollutants, with higher scores givien priority
static int comes_before(int doc_id_a, int doc_id_b, const int *scores) {
    if (scores[doc_id_a] != scores[doc_id_b]) {
        return scores[doc_id_a] > scores[doc_id_b];
    }
    return doc_id_a < doc_id_b;
}

//core search function achieve placeholder_search in common.h  
int placeholder_search(const Index *idx, const char *query, int k, int *out_doc_ids) {
    if (idx == NULL || query == NULL || k <= 0 || out_doc_ids == NULL) {
        return 0;
    }

    //1. split the query words and remove duplicates
    const char *p = query;
    char word[MAX_WORD_LEN];
    char words[MAX_QUERY_WORDS][MAX_WORD_LEN];
    int num_words = 0;

    while (next_token(&p, word)) {
        int is_dup = 0;
        for (int i = 0; i < num_words; i++) {
            if (strcmp(words[i], word) == 0) {
                is_dup = 1;
                break;
            }
        }
        if (!is_dup && num_words < MAX_QUERY_WORDS) {
            strcpy(words[num_words], word);
            num_words++;
        }
    }

    //if there are no effective words(for example "!!!"），then return 0
    if (num_words == 0) {
        return 0;
    }

    //2. initialize these score data
    int *scores = calloc(idx->num_docs, sizeof(int));
    if (scores == NULL) {
        return 0;
    }

    //3. query the index and score it
    for (int i = 0; i < num_words; i++) {
        Term *t = index_lookup(idx, words[i]);
        if (t != NULL) {
            for (Posting *post = t->first; post != NULL; post = post->next) {
                if (post->doc_id >= 0 && post->doc_id < idx->num_docs) {
                    scores[post->doc_id] += post->freq;
                }
            }
        }
    }

    //4.collect all the document IDs that match the criteria
    int *matched_docs = malloc(idx->num_docs * sizeof(int));
    if (matched_docs == NULL) {
        free(scores);
        return 0;
    }
    
    int matched_count = 0;
    for (int i = 0; i < idx->num_docs; i++) {
        if (scores[i] > 0) {
            matched_docs[matched_count] = i;
            matched_count++;
        }
    }

    //5.selection sort: only sort the first k elements（min(k, matched_count)）
    int limit = (k < matched_count) ? k : matched_count;
    for (int i = 0; i < limit; i++) {
        int best = i;
        for (int j = i + 1; j < matched_count; j++) {
            if (comes_before(matched_docs[j], matched_docs[best], scores)) {
                best = j;
            }
        }
        if (best != i) {
            int temp = matched_docs[i];
            matched_docs[i] = matched_docs[best];
            matched_docs[best] = temp;
        }
    }

    //6. store the ids of the top k sorted documents in out_doc_ids
    for (int i = 0; i < limit; i++) {
        out_doc_ids[i] = matched_docs[i];
    }

    //7. release the memory
    free(scores);
    free(matched_docs);

    // return
    return limit;
}