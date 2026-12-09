// Search-result snippets, term-frequency text bars and report.txt/report.csv export
// (kataletronella-cyber, ported from main2.c to work on the real index and files)

#include <ctype.h>
#include <string.h>
#include "common.h"

#define SNIPPET_CONTEXT  35   // characters shown on each side of the matched word
#define SNIPPET_FALLBACK 90   // characters shown when no query word is in the document

/* ---------- small helpers ---------- */

// copies src into dst, turning every run of whitespace into one space
static void flatten_whitespace(const char *src, char *dst, size_t size)
{
    size_t i = 0, j = 0;
    int in_space = 0;
    while (src[i] != '\0' && j + 1 < size) {
        unsigned char ch = (unsigned char)src[i];
        if (isspace(ch)) {
            if (!in_space && j > 0) {
                dst[j++] = ' ';
                in_space = 1;
            }
        } else {
            dst[j++] = (char)ch;
            in_space = 0;
        }
        i++;
    }
    if (j > 0 && dst[j - 1] == ' ') {
        j--;
    }
    dst[j] = '\0';
}

// appends n characters of s to out, never writing past size (unlike adding up snprintf's return)
static void append_n(char *out, size_t size, size_t *used, const char *s, size_t n)
{
    if (*used + 1 >= size) {
        return;
    }
    size_t room = size - 1 - *used;
    if (n > room) {
        n = room;
    }
    memcpy(out + *used, s, n);
    *used += n;
    out[*used] = '\0';
}

// splits the query into its distinct words, cleaned the same way as the index. Returns how many.
static int query_words(const char *query, char words[][MAX_WORD_LEN], int max)
{
    const char *p = query;
    char w[MAX_WORD_LEN];
    int n = 0;
    while (next_token(&p, w)) {
        int seen = 0;
        for (int i = 0; i < n; i++) {
            if (strcmp(words[i], w) == 0) {
                seen = 1;
                break;
            }
        }
        if (!seen && n < max) {
            strcpy(words[n], w);
            n++;
        }
    }
    return n;
}

/* ---------- 1. Search-result snippets ---------- */

// builds "...context [Word] context..." around the first query word found in the file.
// Words are matched whole (so "art" does not match inside "start"), ignoring case.
// Returns 1 if a query word was found, 0 if not (out then holds the start of the document),
// -1 if the file could not be read.
int make_snippet_terms(const char *path, char words[][MAX_WORD_LEN], int nwords,
                       char *out, size_t size)
{
    if (size == 0) {
        return -1;
    }
    out[0] = '\0';

    char *text = read_whole_file(path, NULL);
    if (text == NULL) {
        str_copy(out, size, "(could not read the document)");
        return -1;
    }
    size_t raw_len = strlen(text);
    char *flat = xmalloc(raw_len + 1);
    flatten_whitespace(text, flat, raw_len + 1);
    free(text);

    // walk the words of the flattened text and stop at the first one in the query
    size_t len = strlen(flat);
    size_t best_pos = len, best_len = 0;
    size_t i = 0;
    while (i < len && best_pos == len) {
        while (i < len && !isalnum((unsigned char)flat[i])) {
            i++;
        }
        size_t start = i;
        char w[MAX_WORD_LEN];
        size_t wl = 0;
        while (i < len && isalnum((unsigned char)flat[i])) {
            if (wl + 1 < sizeof w) {
                w[wl++] = (char)tolower((unsigned char)flat[i]);
            }
            i++;
        }
        w[wl] = '\0';
        for (int q = 0; q < nwords && wl > 0; q++) {
            if (strcmp(w, words[q]) == 0) {
                best_pos = start;
                best_len = i - start;
                break;
            }
        }
    }

    size_t used = 0;
    int found = (best_pos < len);
    if (!found) {
        size_t n = len < SNIPPET_FALLBACK ? len : SNIPPET_FALLBACK;
        append_n(out, size, &used, flat, n);
        if (n < len) {
            append_n(out, size, &used, "...", 3);
        }
    } else {
        size_t start = best_pos > SNIPPET_CONTEXT ? best_pos - SNIPPET_CONTEXT : 0;
        size_t end = best_pos + best_len + SNIPPET_CONTEXT;
        if (end > len) {
            end = len;
        }
        if (start > 0) {
            append_n(out, size, &used, "...", 3);
        }
        append_n(out, size, &used, flat + start, best_pos - start);
        append_n(out, size, &used, "[", 1);
        append_n(out, size, &used, flat + best_pos, best_len);
        append_n(out, size, &used, "]", 1);
        append_n(out, size, &used, flat + best_pos + best_len, end - (best_pos + best_len));
        if (end < len) {
            append_n(out, size, &used, "...", 3);
        }
    }
    free(flat);
    return found;
}

// same, for a plain query: the snippet is built around its own words
int make_snippet(const char *path, const char *query, char *out, size_t size)
{
    char words[MAX_QUERY_WORDS][MAX_WORD_LEN];
    int nwords = query_words(query, words, MAX_QUERY_WORDS);
    return make_snippet_terms(path, words, nwords, out, size);
}

// how many times the words in words[] appear in document doc, from the index
int query_match_count_terms(const Index *idx, char words[][MAX_WORD_LEN], int nwords, int doc)
{
    int total = 0;
    for (int i = 0; i < nwords; i++) {
        Term *t = index_lookup(idx, words[i]);
        if (t == NULL) {
            continue;
        }
        for (Posting *p = t->first; p != NULL; p = p->next) {
            if (p->doc_id == doc) {
                total += p->freq;
                break;
            }
        }
    }
    return total;
}

// how many times the query's distinct words appear in document doc, from the index
int query_match_count(const Index *idx, const char *query, int doc)
{
    char words[MAX_QUERY_WORDS][MAX_WORD_LEN];
    int nwords = query_words(query, words, MAX_QUERY_WORDS);
    return query_match_count_terms(idx, words, nwords, doc);
}

/* ---------- 2. Document preview and term-frequency bars ---------- */

typedef struct {
    char word[MAX_WORD_LEN];
    int  count;
} TermCount;

// most frequent first, then alphabetical so the order is always the same
static int cmp_term_count(const void *a, const void *b)
{
    const TermCount *ta = a;
    const TermCount *tb = b;
    if (tb->count != ta->count) {
        return tb->count - ta->count;
    }
    return strcmp(ta->word, tb->word);
}

// prints the first n entries of terms[] (already sorted) as text bars
static void print_bars(const TermCount *terms, int n, int max_bar)
{
    if (n == 0) {
        printf("  (No terms found)\n");
        return;
    }
    int highest = terms[0].count > 0 ? terms[0].count : 1;
    for (int k = 0; k < n; k++) {
        int bar_len = (int)((long)terms[k].count * max_bar / highest);
        if (bar_len < 1 && terms[k].count > 0) {
            bar_len = 1;
        }
        printf("  %-14s | ", terms[k].word);
        for (int b = 0; b < max_bar; b++) {
            putchar(b < bar_len ? '#' : ' ');
        }
        printf(" (%d)\n", terms[k].count);
    }
}

// prints the top_n most frequent words of one file as text bars. Returns 0, or -1 if unreadable.
int print_file_term_bars(const char *path, int top_n, int max_bar)
{
    char *text = read_whole_file(path, NULL);
    if (text == NULL) {
        printf("  (could not read the document)\n");
        return -1;
    }

    // no fixed limit on distinct words, so long documents are counted correctly
    TermCount *terms = NULL;
    int n = 0, cap = 0;
    const char *p = text;
    char w[MAX_WORD_LEN];
    while (next_token(&p, w)) {
        int found = -1;
        for (int k = 0; k < n; k++) {
            if (strcmp(terms[k].word, w) == 0) {
                found = k;
                break;
            }
        }
        if (found >= 0) {
            terms[found].count++;
            continue;
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            terms = xrealloc(terms, (size_t)cap * sizeof(TermCount));
        }
        strcpy(terms[n].word, w);
        terms[n].count = 1;
        n++;
    }
    free(text);

    if (n > 0) {
        qsort(terms, (size_t)n, sizeof(TermCount), cmp_term_count);
    }
    int limit = n < top_n ? n : top_n;
    printf("  Top %d frequent terms:\n", limit);
    print_bars(terms, limit, max_bar);
    free(terms);
    return 0;
}

// prints the top_n words of the whole collection (total occurrences, from the index) as bars
void print_collection_term_bars(const Index *idx, int top_n, int max_bar)
{
    if (top_n <= 0) {
        return;
    }
    TermCount *top = xmalloc((size_t)top_n * sizeof(TermCount));
    int n = 0;

    for (int b = 0; b < NUM_BUCKETS; b++) {
        for (Term *t = idx->buckets[b]; t != NULL; t = t->next) {
            TermCount c;
            c.count = 0;
            for (Posting *p = t->first; p != NULL; p = p->next) {
                c.count += p->freq;
            }
            str_copy(c.word, sizeof c.word, t->text);

            // keep the best top_n seen so far, in order (insertion into a short sorted list)
            if (n == top_n && cmp_term_count(&c, &top[n - 1]) >= 0) {
                continue;
            }
            int pos = (n < top_n) ? n++ : top_n - 1;
            while (pos > 0 && cmp_term_count(&c, &top[pos - 1]) < 0) {
                top[pos] = top[pos - 1];
                pos--;
            }
            top[pos] = c;
        }
    }

    printf("Top %d terms in the collection:\n", n);
    print_bars(top, n, max_bar);
    free(top);
}

// View Document: file name, a whitespace-cleaned preview, then its top terms as bars
int show_document(const char *path, int number, int preview_chars)
{
    char *text = read_whole_file(path, NULL);
    if (text == NULL) {
        printf("Could not read document #%d (%s)\n", number, path);
        return -1;
    }
    size_t raw_len = strlen(text);
    char *flat = xmalloc(raw_len + 1);
    flatten_whitespace(text, flat, raw_len + 1);
    free(text);

    size_t len = strlen(flat);
    printf("\n--- Document #%d: %s ---\n", number, path);
    if ((int)len > preview_chars) {
        printf("Preview: %.*s...\n\n", preview_chars, flat);
    } else {
        printf("Preview: %s\n\n", flat);
    }
    free(flat);
    return print_file_term_bars(path, 5, 20);
}

/* ---------- 3. report.txt and report.csv ---------- */

// writes one CSV field, quoted only when it contains a comma, quote or line break
static void write_csv_cell(FILE *fp, const char *val)
{
    if (val == NULL) {
        val = "";
    }
    if (strpbrk(val, ",\"\r\n") == NULL) {
        fputs(val, fp);
        return;
    }
    fputc('"', fp);
    for (const char *p = val; *p != '\0'; p++) {
        if (*p == '"') {
            fputc('"', fp);
        }
        fputc(*p, fp);
    }
    fputc('"', fp);
}

// saves the last search results and the run statistics to txt_path and csv_path.
// idx may be NULL if no index is ready. Returns 0 on success, -1 if a file could not be written.
int save_reports(const Index *idx, const SearchResult *results, int n_results,
                 const ReportInfo *info, const char *txt_path, const char *csv_path)
{
    const char *last_query = info->query;
    int top_k = info->top_k;
    int searches_run = info->searches_run;
    FILE *ftxt = fopen(txt_path, "w");
    FILE *fcsv = fopen(csv_path, "w");
    if (ftxt == NULL || fcsv == NULL) {
        if (ftxt != NULL) {
            fclose(ftxt);
        }
        if (fcsv != NULL) {
            fclose(fcsv);
        }
        return -1;
    }
    const char *query = (last_query != NULL && last_query[0] != '\0') ? last_query : "(none)";
    const char *expanded = (info->expanded != NULL && info->expanded[0] != '\0') ? info->expanded : "(none)";
    const char *fuzzy = info->fuzzy_on ? "ON" : "OFF";
    int num_docs = idx ? idx->num_docs : 0;

    /* report.txt */
    fprintf(ftxt, "=== Document Search Report ===\n");
    fprintf(ftxt, "Documents in collection: %d\n", num_docs);
    if (idx != NULL) {
        fprintf(ftxt, "Total terms: %ld\n", index_total_terms(idx));
        fprintf(ftxt, "Unique terms: %d\n", idx->unique_terms);
    }
    fprintf(ftxt, "Top-K setting: %d\n", top_k);
    fprintf(ftxt, "Searches run: %d\n", searches_run);
    fprintf(ftxt, "Fuzzy search (last query): %s\n", fuzzy);
    fprintf(ftxt, "Last query (as typed): %s\n", query);
    fprintf(ftxt, "Words searched: %s\n\n", expanded);
    if (n_results > 0 && idx != NULL) {
        fprintf(ftxt, "Top search results:\n");
        for (int i = 0; i < n_results; i++) {
            fprintf(ftxt, "%d. [Doc #%d] %s (matches=%d)\n   Snippet: %s\n",
                    i + 1, results[i].doc + 1, idx->docs[results[i].doc].path,
                    results[i].matches, results[i].snippet);
        }
    } else {
        fprintf(ftxt, "No search results recorded yet.\n");
    }

    if (info->eval != NULL) {
        fprintf(ftxt, "\nEvaluation on the query file (top %d):\n", info->eval->k);
        print_evaluation(ftxt, info->eval);
    }

    /* report.csv: one header for every row, so any CSV reader can load it as one table.
       search_result rows fill rank..snippet, statistic rows fill metric and value. */
    fprintf(fcsv, "record_type,rank,doc_id,path,matches,snippet,metric,value\n");
    for (int i = 0; i < n_results && idx != NULL; i++) {
        fprintf(fcsv, "search_result,%d,%d,", i + 1, results[i].doc + 1);
        write_csv_cell(fcsv, idx->docs[results[i].doc].path);
        fprintf(fcsv, ",%d,", results[i].matches);
        write_csv_cell(fcsv, results[i].snippet);
        fprintf(fcsv, ",,\n");
    }
    fprintf(fcsv, "statistic,,,,,,total_documents,%d\n", num_docs);
    if (idx != NULL) {
        fprintf(fcsv, "statistic,,,,,,total_terms,%ld\n", index_total_terms(idx));
        fprintf(fcsv, "statistic,,,,,,unique_terms,%d\n", idx->unique_terms);
    }
    fprintf(fcsv, "statistic,,,,,,top_k,%d\n", top_k);
    fprintf(fcsv, "statistic,,,,,,searches_run,%d\n", searches_run);
    fprintf(fcsv, "statistic,,,,,,last_result_count,%d\n", n_results);
    fprintf(fcsv, "statistic,,,,,,fuzzy_search,%s\n", fuzzy);
    fprintf(fcsv, "statistic,,,,,,last_query,");
    write_csv_cell(fcsv, query);
    fputc('\n', fcsv);
    fprintf(fcsv, "statistic,,,,,,words_searched,");
    write_csv_cell(fcsv, expanded);
    fputc('\n', fcsv);
    if (info->eval != NULL) {
        const EvalResult *e = info->eval;
        fprintf(fcsv, "evaluation,,,,,,queries_judged,%d\n", e->judged);
        fprintf(fcsv, "evaluation,,,,,,mean_p_at_%d,%.4f\n", e->k, e->precision);
        fprintf(fcsv, "evaluation,,,,,,mean_r_at_%d,%.4f\n", e->k, e->recall);
        fprintf(fcsv, "evaluation,,,,,,mrr,%.4f\n", e->mrr);
        fprintf(fcsv, "evaluation,,,,,,map_at_%d,%.4f\n", e->k, e->map);
        fprintf(fcsv, "evaluation,,,,,,ndcg_at_%d,%.4f\n", e->k, e->ndcg);
    }

    int ok = !ferror(ftxt) && !ferror(fcsv);
    if (fclose(ftxt) != 0) {
        ok = 0;
    }
    if (fclose(fcsv) != 0) {
        ok = 0;
    }
    return ok ? 0 : -1;
}
