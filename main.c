#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "common.h"
#include "indexer.h"

/* collections this small get one line per document in the statistics */
#define SMALL_COLLECTION 10

/* characters of a document shown by View Document */
#define PREVIEW_CHARS 400

int get_safe_choice(int *choice) {
    char buffer[256];
    
    if (fgets(buffer, sizeof(buffer), stdin) == NULL) {
        return 0; 
    }
    
    if (strchr(buffer, '\n') == NULL) {
        int c;
        while ((c = getchar()) != '\n' && c != EOF);
    }
    
    char *endptr;
    long val = strtol(buffer, &endptr, 10);
    
    if (endptr == buffer) return -1;
    
    while (*endptr != '\0') {
        if (*endptr != '\n' && *endptr != ' ' && *endptr != '\r' && *endptr != '\t') {
            return -1;
        }
        endptr++;
    }
    
    *choice = (int)val;
    return 1;
}

/* Asks the user for a file name. Shared by options 1, 8 and 9.
   Returns 1 if a name was entered, 0 if the line was empty or input ended. */
int ask_file_name(const char *prompt, char *name, size_t size) {
    printf("%s", prompt);

    if (fgets(name, (int)size, stdin) == NULL) {
        name[0] = '\0';
        return 0;
    }

    if (strchr(name, '\n') == NULL) {
        int c;
        while ((c = getchar()) != '\n' && c != EOF);
    }

    name[strcspn(name, "\r\n")] = '\0';
    return name[0] != '\0';
}

int main(void) {
    int choice = -1;
    int collection_loaded = 0;
    int index_ready = 0;
    int has_results_or_stats = 0;

    Document *docs = NULL;
    int doc_count = 0;
    Index idx;
    char file_name[MAX_PATH_LEN];

    /* last search, kept for Save Report */
    int top_k = 10;
    int searches_run = 0;
    char last_query[MAX_PATH_LEN] = "";
    static SearchResult last_results[MAX_K];
    int last_count = 0;
    int fuzzy_on = 0;                 /* option 10 */
    int last_fuzzy = 0;               /* the setting the last search used */
    EvalResult eval;                  /* option 11 */
    int eval_done = 0;
    static QueryPlan plan;            /* how the last query was understood */
    static char last_expanded[MAX_QUERY_TERMS * MAX_WORD_LEN] = "";

    /* the index is always initialised, so index_free and index_load are safe at any time */
    index_init(&idx);

    do {
        printf("\n===== Document Search =====\n");
        printf("1. Load Collection\n");
        printf("2. Build Index\n");
        printf("3. Show Statistics\n");
        printf("4. Search\n");
        printf("5. View Document\n");
        printf("6. Set Number of Results (current: %d)\n", top_k);
        printf("7. Save Report\n");
        printf("8. Save Index\n");
        printf("9. Load Index\n");
        printf("10. Fuzzy Search: %s\n", fuzzy_on ? "ON" : "OFF");
        printf("11. Evaluate on Cranfield\n");
        printf("0. Exit\n");
        printf("Choice: ");

        int status = get_safe_choice(&choice);
        if (status == 0) {
            printf("End of input. Exiting.\n");
            break;
        }
        if (status != 1) {
            printf("Invalid input. Please enter a number.\n");
            continue;
        }

        switch (choice) {
            case 1:
                if (!ask_file_name("List file or folder: ", file_name, sizeof(file_name))) {
                    printf("No file name entered.\n");
                    break;
                }

                /* load into temporary variables, so a failed load cannot damage what we have */
                {
                    int new_count = 0;
                    Document *new_docs = load_input(file_name, &new_count);
                    if (new_docs == NULL || new_count == 0) {
                        free(new_docs);
                        printf("Could not load a collection from %s\n", file_name);
                        if (collection_loaded) {
                            printf("The previous collection and index were kept.\n");
                        }
                        break;
                    }

                    /* the new collection is good: replace the old one and its index */
                    free(docs);
                    index_free(&idx);
                    docs = new_docs;
                    doc_count = new_count;
                }
                index_ready = 0;
                has_results_or_stats = 0;
                last_count = 0;
                last_query[0] = '\0';
                last_expanded[0] = '\0';
                eval_done = 0;
                collection_loaded = 1;
                printf("Collection loaded successfully.\n");
                break;

            case 2:
                if (!collection_loaded) {
                    printf("Please load a collection first (option 1).\n");
                    break;
                }
                index_free(&idx);
                index_init(&idx);
                index_ready = 0;
                last_count = 0;
                last_query[0] = '\0';
                last_expanded[0] = '\0';
                eval_done = 0;
                {
                    int indexed = build_index(&idx, docs, doc_count);
                    if (indexed < 0) {
                        index_free(&idx);
                        printf("Error building index.\n");
                        break;
                    }
                    index_ready = 1;
                    printf("Index built successfully (%d documents indexed).\n", indexed);
                }
                break;

            case 3:
                if (!index_ready) {
                    printf("Please build or load an index first.\n");
                    break;
                }
                printf("--- Statistics ---\n");
                printf("Documents:    %d\n", idx.num_docs);
                printf("Total terms:  %ld\n", index_total_terms(&idx));
                printf("Unique terms: %d\n", idx.unique_terms);
                printf("Postings:     %d\n", idx.posting_count);

                if (idx.num_docs <= SMALL_COLLECTION) {
                    for (int i = 0; i < idx.num_docs; i++) {
                        printf("  %s: %d total terms, %d unique\n", idx.docs[i].path,
                               idx.docs[i].total_terms, idx.docs[i].unique_terms);
                    }
                }
                {
                    int empty_docs = 0;
                    for (int i = 0; i < idx.num_docs; i++) {
                        if (idx.docs[i].total_terms == 0) {
                            if (empty_docs == 0) {
                                printf("Documents with 0 terms:\n");
                            }
                            printf("  %s\n", idx.docs[i].path);
                            empty_docs++;
                        }
                    }
                    if (empty_docs == 0) {
                        printf("Documents with 0 terms: none\n");
                    } else {
                        printf("(%d documents with 0 terms)\n", empty_docs);
                    }
                }
                print_memory_estimate(stdout, &idx);
                printf("\n");
                print_collection_term_bars(&idx, 10, 30);
                if (idx.num_docs <= SMALL_COLLECTION) {
                    for (int i = 0; i < idx.num_docs; i++) {
                        printf("\n[Doc #%d] %s\n", i + 1, idx.docs[i].path);
                        print_file_term_bars(idx.docs[i].path, 5, 18);
                    }
                }
                has_results_or_stats = 1;
                break;

            case 4:
                if (!index_ready) {
                    printf("Please build or load an index first.\n");
                    break;
                }
                {
                    char query[MAX_PATH_LEN];
                    if (!ask_file_name("Enter search query: ", query, sizeof(query))) {
                        printf("Query cannot be empty.\n");
                        break;
                    }
                    int ids[MAX_K];
                    int n = run_query(&idx, query, fuzzy_on, top_k, ids, &plan);
                    if (plan.notes[0] != '\0') {
                        printf("%s", plan.notes);
                    }
                    if (n < 0) {
                        printf("%s\n", plan.error);
                        break;
                    }
                    for (int i = 0; i < n; i++) {
                        last_results[i].doc = ids[i];
                        last_results[i].matches =
                            query_match_count_terms(&idx, plan.terms, plan.n_terms, ids[i]);
                        make_snippet_terms(idx.docs[ids[i]].path, plan.terms, plan.n_terms,
                                           last_results[i].snippet, sizeof(last_results[i].snippet));
                    }
                    last_count = n;
                    str_copy(last_query, sizeof(last_query), query);
                    str_copy(last_expanded, sizeof(last_expanded), plan.expanded);
                    last_fuzzy = plan.fuzzy_on || plan.fuzzy_retry;
                    searches_run++;

                    printf("\n--- Top %d search results for \"%s\" ---\n", n, query);
                    if (n == 0) {
                        printf("No matching documents found.\n");
                    }
                    for (int i = 0; i < n; i++) {
                        printf("%d. [Doc #%d] %s (matches: %d)\n   %s\n", i + 1,
                               last_results[i].doc + 1, idx.docs[last_results[i].doc].path,
                               last_results[i].matches, last_results[i].snippet);
                    }
                }
                has_results_or_stats = 1;
                break;

            case 5:
                if (!collection_loaded) {
                    printf("Please load a collection first.\n");
                    break;
                }
                {
                    /* the index's paths when it is ready, else the loaded collection's */
                    int total = index_ready ? idx.num_docs : doc_count;
                    printf("Enter document number (1-%d): ", total);
                    int number = 0;
                    if (get_safe_choice(&number) != 1 || number < 1 || number > total) {
                        printf("Invalid document number.\n");
                        break;
                    }
                    const char *path = index_ready ? idx.docs[number - 1].path : docs[number - 1].path;
                    if (show_document(path, number, PREVIEW_CHARS) == 0) {
                        has_results_or_stats = 1;
                    }
                }
                break;

            case 7:
                if (!has_results_or_stats) {
                    printf("Nothing to save yet.\n");
                    break;
                }
                {
                    ReportInfo info;
                    info.query = last_query;
                    info.expanded = last_expanded;
                    info.fuzzy_on = last_fuzzy;
                    info.top_k = top_k;
                    info.searches_run = searches_run;
                    info.eval = eval_done ? &eval : NULL;
                    if (save_reports(index_ready ? &idx : NULL, last_results, last_count, &info,
                                     "report.txt", "report.csv") != 0) {
                        printf("Error saving report files.\n");
                    } else {
                        printf("Reports saved to report.txt and report.csv\n");
                    }
                }
                break;

            case 10:
                fuzzy_on = !fuzzy_on;
                printf("Fuzzy search is now %s.\n", fuzzy_on ? "ON (every word also matches words up to 2 edits away)" : "OFF");
                break;

            case 6:
                printf("Enter number of top results (1-%d): ", MAX_K);
                {
                    int k = 0;
                    if (get_safe_choice(&k) != 1 || k < 1 || k > MAX_K) {
                        printf("Please enter a whole number from 1 to %d.\n", MAX_K);
                    } else {
                        top_k = k;
                        printf("Number of results set to %d.\n", top_k);
                    }
                }
                break;

            case 8:
                if (!index_ready) {
                    printf("Please build or load an index first.\n");
                    break;
                }
                if (!ask_file_name("Save index to file: ", file_name, sizeof(file_name))) {
                    printf("No file name entered.\n");
                    break;
                }
                if (index_save(&idx, file_name) != 0) {
                    printf("Error saving index.\n");
                    break;
                }
                printf("Index saved to %s\n", file_name);
                break;

            case 9:
                if (!ask_file_name("Load index from file: ", file_name, sizeof(file_name))) {
                    printf("No file name entered.\n");
                    break;
                }
                /* on failure index_load leaves the current index as it was */
                if (index_load(&idx, file_name) != 0) {
                    printf("Error loading index.\n");
                    break;
                }
                index_ready = 1;
                last_count = 0;
                last_query[0] = '\0';
                last_expanded[0] = '\0';
                eval_done = 0;
                printf("Index loaded successfully (%d documents).\n", idx.num_docs);
                if (collection_loaded && idx.num_docs != doc_count) {
                    printf("Warning: this index has %d documents but the loaded collection has %d.\n",
                           idx.num_docs, doc_count);
                    printf("It may belong to a different collection.\n");
                }
                break;

            case 11:
                if (!index_ready) {
                    printf("Please build or load an index first.\n");
                    break;
                }
                {
                    char qfile[MAX_PATH_LEN];
                    char rfile[MAX_PATH_LEN];
                    if (!ask_file_name("Query file (e.g. data/cranfield/raw/cran.qry.xml): ", qfile, sizeof(qfile)) ||
                        !ask_file_name("Qrels file (e.g. data/cranfield/raw/cranqrel.trec.txt): ", rfile, sizeof(rfile))) {
                        printf("No file name entered.\n");
                        break;
                    }
                    QrelList qrels = { NULL, 0 };
                    qrels_load(&qrels, rfile);
                    if (qrels.count == 0) {
                        printf("Could not load any judgements from %s\n", rfile);
                        qrels_free(&qrels);
                        break;
                    }
                    EvalResult r;
                    if (evaluate_corpus(&idx, qfile, &qrels, 10, &r) != 0) {
                        printf("Evaluation failed.\n");
                    } else {
                        printf("\n--- Evaluation (top 10, TF-IDF ranking) ---\n");
                        print_evaluation(stdout, &r);
                        eval = r;
                        eval_done = 1;
                        has_results_or_stats = 1;
                    }
                    qrels_free(&qrels);
                }
                break;

            case 0:
                printf("Exiting program...\n");
                break;

            default:
                printf("Unknown option. Choose between 0 and 11.\n");
        }
    } while (choice != 0);

    /* reached from option 0 and from end of input */
    free(docs);
    index_free(&idx);

    return 0;
}
