#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>

/* Longest word kept: 63 characters + ('\0')*/
#define MAX_WORD_LEN 64

/* Longest file path  */
#define MAX_PATH_LEN 512

/* One record per document in the collection */
typedef struct {
    int  id;             /* position in the array*/
    char path[MAX_PATH_LEN];
    int  total_terms;    /* every token counted */
    int  unique_terms;   /* distinct words*/
    char  *title;        /* short title, NULL if not set (src/document.c) */
    char  *text;         /* cached text, NULL if not loaded (src/document.c) */
    size_t text_len;     /* length of text in bytes */
} Document;

/*loader.c (Sreenandhu Siju Nair)*/
char *read_whole_file(const char *path, long *out_size);
Document *load_collection(const char *list_path, int *out_count);
Document *load_folder(const char *dir, int *out_count);
Document *load_input(const char *path, int *out_count);

/*tokenizer.c*/
int next_token(const char **pos, char *word);


// index header (Zoyal Ahmed Khan)
#define NUM_BUCKETS 10007 //prime number so words spread more evenly and less collisions 
#define MAX_WORD 255

typedef struct Posting //posting basically says "this term appears in this document how many times"
{
    int doc_id;
    int freq;
    struct Posting *next;
} 
Posting;

typedef struct Term //term is one word, and all the documents it is appearing in
{
    char *text;
    int doc_count; 
    Posting *first; 
    Posting *last; 
    struct Term *next; 
} 
Term;

typedef struct //the whole index
{
    Term *buckets[NUM_BUCKETS];
    int unique_terms; 
    int posting_count; 
    Document *docs; 
    int num_docs;
    int doc_capacity;
} 
Index;

void index_init(Index *idx); //empty index
int index_add_document(Index *idx, const char *path);
int index_add_term(Index *idx, const char *word, int doc_id);
long index_total_terms(const Index *idx);
Term *index_lookup(const Index *idx, const char *word);
void index_free(Index *idx);
int index_check_frequency_sum(const Index *idx);
int index_save(const Index *idx, const char *filename);
int index_load(Index *idx, const char *filename);

/* indexer.c (Sreenandhu Siju Nair)
   Indexing loop: reads every document from load_collection(), splits it
   into words with next_token() and adds each word to the index.
   idx must already be set up with index_init().
   Fills in total_terms and unique_terms of docs[i] as well, so that
   docs[i] and idx->docs[i] describe the same document (id == position).
   Returns the number of documents indexed, or -1 if memory ran out. */
int build_index(Index *idx, Document *docs, int count);

/* util.c - small helpers shared by every module */

/* memory: these never return NULL, they print an error and exit instead */
void *xmalloc(size_t size);
void *xrealloc(void *ptr, size_t size);
char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);   /* copies n bytes and adds '\0' */
void  xfree(void *ptr);

/* growable string buffer, data is always '\0' terminated once something is added */
typedef struct {
    char  *data;   /* NULL while the buffer is empty */
    size_t len;    /* bytes used, not counting the '\0' */
    size_t cap;    /* bytes allocated */
} StrBuf;

void  sb_init(StrBuf *sb);
void  sb_append_char(StrBuf *sb, char c);
void  sb_append(StrBuf *sb, const char *s);
void  sb_append_n(StrBuf *sb, const char *s, size_t n);
char *sb_take(StrBuf *sb);   /* hands the string to the caller (must free), buffer becomes empty */
void  sb_free(StrBuf *sb);

/* strings */
void str_copy(char *out, size_t size, const char *src);   /* always terminates, cuts off if too long */
void str_trim(char *s);                                    /* removes spaces at both ends, in place */
void str_tolower(char *s);                                 /* ASCII letters only, in place */
int  str_ends_with_ci(const char *s, const char *suffix);  /* ignores case, 1 = yes */

/* paths */
void        path_join(char *out, size_t size, const char *dir, const char *name);
const char *path_basename(const char *path);   /* part after the last '/' or '\' */

/* files */
char *read_file(const char *path, size_t *out_len);   /* whole file, caller must free, NULL on failure */
int   read_line(FILE *fp, char *buf, size_t size);    /* one line without the line ending, 0 at end of file */



// Most distinct words we keep from one query
#define MAX_QUERY_WORDS 32
// linear.c 
int linear_scan(const Document *docs, int count, const char *query, int *scores); 

// metrics header (Zoyal Ahmed Khan)
#define MIN_RELEVANCE 1

typedef struct {int query; int doc; int rel;} Qrel;
typedef struct {Qrel *items; int count;} QrelList;

int qrels_load(QrelList *q, const char *filename);
int qrels_relevant_docs(const QrelList *q, int query, int *out, int max);
void qrels_free(QrelList *q);

//results[] = cranfield doc numbers of the top results 
//relevant[] = cranfield doc numbers of all docs relevant for the search
double precision_at_k(const int *results, int n_results, int k, const int *relevant, int n_relevant);
double recall_at_k(const int *results, int n_results, int k, const int *relevant, int n_relevant); //guard against n_relevant = 0 which would divide by 0
double reciprocal_rank(const int *results, int n_results, const int *relevant, int n_relevant);

// metrics advanced feature (Zoyal Ahmed Khan)
double average_precision_at_k(const int *results, int n_results, int k, const int *relevant, int n_relevant); //average of this over all queries is MAP@K
double ndcg_at_k(const int *results, int n_results, int k, const int *relevant, int n_relevant); //1.0 means a perfect ranking

// evaluate header (Zoyal Ahmed Khan)
#define MAX_K 100   // largest K supported

int placeholder_search(const Index *idx, const char *query, int k, int *out_doc_ids);

// search.c: the shared TF-IDF ranking, score += (1 + log(freq)) * log(num_docs / doc_count) per query word
// weights[i] scales word i (exact 1, fuzzy 1/(1 + distance), prefix 1); NULL means all 1.
// groups[i] is the typed word that word i came from: per group a document gets only its best word,
// then the groups are summed. NULL means every word is its own group.
void score_terms(const Index *idx, char terms[][MAX_WORD_LEN], const double *weights,
                 const int *groups, int n, double *scores, unsigned char *matched);
int  rank_top_k(const Index *idx, const double *scores, const unsigned char *matched,
                int k, int *out);   // ties: lower document ID first
int  search_terms(const Index *idx, char terms[][MAX_WORD_LEN], const double *weights,
                  const int *groups, int n, int k, int *out);
#define QUERY_LEN 1024   // longest query kept from a query file
typedef struct { char text[QUERY_LEN]; } QueryText;

typedef struct {
    int queries;      // queries in the file
    int judged;       // queries that have judgements (the averages are over these)
    int k;
    double precision, recall, mrr, map, ndcg;
} EvalResult;

int  load_queries(const char *path, QueryText **out); // TREC <title> XML or one query per line; numbered by position
int  evaluate_corpus(const Index *idx, const char *queries_file, const QrelList *qrels, int k, EvalResult *out); // runs every query, compares to qrels, fills the averages
void print_evaluation(FILE *dest, const EvalResult *r);

// advanced feature: sorted index header (Zoyal Ahmed Khan)
typedef struct { // (word, doc) pair, used for sorting
    const char *word; 
    int doc;
} Pair;

typedef struct //one posting, no next pointer needed because they sit next to each other
{
    int doc_id;
    int freq;
}
SortedPosting;

typedef struct //one term, its postings are a block inside the postings array
{
    const char *text; //the word
    int doc_count; //how many postings this term has
    int first; //where its postings start in the postings array
}
SortedTerm;

typedef struct //the whole sorted index
{
    SortedTerm *terms; //in alphabetical order
    int num_terms;
    SortedPosting *postings; //all postings back to back, grouped by term
    int num_postings;
    char *pool; //all the words stored together in one block
    size_t pool_size;
}
SortedIndex;

int sorted_build(SortedIndex *s, const char *const *words, const int *doc_ids, long n_tokens);
const SortedTerm *sorted_lookup(const SortedIndex *s, const char *word); //binary search, NULL if the word is not there
void sorted_free(SortedIndex *s);
size_t sorted_memory_bytes(const SortedIndex *s); //estimate from sizeof, ignores the extra bytes malloc adds
size_t hash_index_memory_bytes(const Index *idx); //same estimate for the hash index

/* fuzzy.c (Sreenandhu Siju Nair) */
#define MAX_FUZZY_DIST 2
#define MAX_FUZZY_MATCHES 32

typedef struct {
    char word[MAX_WORD_LEN];
    int  dist;
    int  doc_count;   /* how many documents contain the word */
} FuzzyMatch;

int edit_distance_bounded(const char *a, const char *b, int max);
int fuzzy_terms(const Index *idx, const char *word, int max_dist,
                FuzzyMatch *out, int max_out);

#define MIN_PREFIX_LEN 2

int prefix_terms(const Index *idx, const char *prefix, FuzzyMatch *out, int max_out);

/* phrase.c (Sreenandhu Siju Nair) */
#define MAX_PHRASE_WORDS 8

int phrase_count_in_file(const char *path, char words[][MAX_WORD_LEN], int n);
int phrase_search(const Index *idx, const char *phrase, int *scores, int *out_checked);

/* display.c (kataletronella-cyber): snippets, term-frequency bars, report export */
#define MAX_SNIPPET 512

typedef struct {
    int  doc;                    /* document id in the index (0-based) */
    int  matches;                /* how many times the query words appear in it */
    char snippet[MAX_SNIPPET];   /* "...context [Word] context..." */
} SearchResult;

int  make_snippet(const char *path, const char *query, char *out, size_t size);
int  make_snippet_terms(const char *path, char words[][MAX_WORD_LEN], int nwords,
                        char *out, size_t size);
int  query_match_count(const Index *idx, const char *query, int doc);
int  query_match_count_terms(const Index *idx, char words[][MAX_WORD_LEN], int nwords, int doc);
int  print_file_term_bars(const char *path, int top_n, int max_bar);
void print_collection_term_bars(const Index *idx, int top_n, int max_bar);
int  show_document(const char *path, int number, int preview_chars);
/* what Save Report writes besides the results */
typedef struct {
    const char *query;      /* last query as typed */
    const char *expanded;   /* index words it was turned into */
    int fuzzy_on;           /* 1 if the last query used fuzzy matching (option 10 or the retry) */
    int top_k;
    int searches_run;
    const EvalResult *eval; /* menu option 11, NULL if not run */
} ReportInfo;

int  save_reports(const Index *idx, const SearchResult *results, int n_results,
                  const ReportInfo *info, const char *txt_path, const char *csv_path);

/* query.c: menu query syntax. "a phrase" must appear as written, word* is a prefix,
   other words are matched exactly (or by the closest fuzzy match if not in the index) */
#define MAX_QUERY_TERMS   256    /* index words one query can expand into */
#define MAX_QUERY_PHRASES 4
#define QUERY_TEXT_LEN    1024
#define QUERY_NOTE_LEN    2048

typedef struct {
    char terms[MAX_QUERY_TERMS][MAX_WORD_LEN];   /* index words used for ranking */
    double weights[MAX_QUERY_TERMS];             /* how much each word counts: exact 1, fuzzy 1/(1 + distance) */
    int    groups[MAX_QUERY_TERMS];              /* which typed word each index word came from */
    int    n_groups;
    int  n_terms;
    char phrases[MAX_QUERY_PHRASES][QUERY_TEXT_LEN];
    int  n_phrases;
    int  fuzzy_on;       /* every word was expanded to all its fuzzy matches */
    int  fuzzy_retry;    /* 1 if zero results caused a retry with fuzzy on every word */
    char expanded[MAX_QUERY_TERMS * MAX_WORD_LEN];   /* terms joined with spaces */
    char notes[QUERY_NOTE_LEN];   /* messages for the user, one per line */
    char error[256];              /* why the query could not be run */
} QueryPlan;

int run_query(const Index *idx, const char *raw, int fuzzy_on, int k, int *out, QueryPlan *plan);

/* memstats.c: memory estimate for the hash index = sizeof(Document) x docs
   + sizeof(Term) x unique terms + sizeof(Posting) x postings + the stored word text */
typedef struct {
    size_t documents, terms, postings, text, total;   /* bytes */
} MemEstimate;

void index_memory_estimate(const Index *idx, MemEstimate *m);
void print_memory_estimate(FILE *dest, const Index *idx);

#endif
