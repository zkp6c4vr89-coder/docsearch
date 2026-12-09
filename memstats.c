// Memory estimate for the hash index, from sizeof of each record
// (malloc's own overhead and the bucket array are not counted)

#include <string.h>
#include "common.h"

void index_memory_estimate(const Index *idx, MemEstimate *m)
{
    memset(m, 0, sizeof *m);
    m->documents = (size_t)idx->num_docs * sizeof(Document);
    m->terms = (size_t)idx->unique_terms * sizeof(Term);
    m->postings = (size_t)idx->posting_count * sizeof(Posting);
    for (int b = 0; b < NUM_BUCKETS; b++) {
        for (Term *t = idx->buckets[b]; t != NULL; t = t->next) {
            m->text += strlen(t->text) + 1;   // the stored word and its '\0'
        }
    }
    m->total = m->documents + m->terms + m->postings + m->text;
}

void print_memory_estimate(FILE *dest, const Index *idx)
{
    MemEstimate m;
    index_memory_estimate(idx, &m);
    fprintf(dest, "Memory estimate: %.2f MB\n", m.total / 1048576.0);
    // %lu with casts, because %zu is not supported by older Windows C libraries
    fprintf(dest, "  documents %d x %lu B = %lu B\n", idx->num_docs,
            (unsigned long)sizeof(Document), (unsigned long)m.documents);
    fprintf(dest, "  terms     %d x %lu B = %lu B\n", idx->unique_terms,
            (unsigned long)sizeof(Term), (unsigned long)m.terms);
    fprintf(dest, "  postings  %d x %lu B = %lu B\n", idx->posting_count,
            (unsigned long)sizeof(Posting), (unsigned long)m.postings);
    fprintf(dest, "  word text %lu B\n", (unsigned long)m.text);
}
