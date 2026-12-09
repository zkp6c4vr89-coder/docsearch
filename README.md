# docsearch

A document search engine in C99: loads a collection of text files, builds an inverted index
(hash table of terms, each with a list of postings), and answers ranked, phrase, prefix and fuzzy queries
from a text menu.

## Building

```
make              # ./search, the menu program
make test         # ./search_test, the main test harness
make test_adv     # ./test_adv, tests for MAP, NDCG and the sorted index
make bench        # ./bench, search modes: timing and precision
make bench_index  # ./bench_index, hash index vs sorted index on a synthetic corpus
make sanitize     # ./search_asan, the menu built with AddressSanitizer + UBSan
make clean
```

Every target builds with `-Wall -Wextra -std=c99` and no warnings.

## Data

The datasets are not in git (see `.gitignore`); put them under `data/`:

- `data/cranfield/raw/` - `cran.all.1400.xml`, `cran.qry.xml`, `cranqrel.trec.txt`.
  Split the collection into one file per document with
  `make split_cranfield && ./split_cranfield data/cranfield/raw/cran.all.1400.xml data/cranfield/docs`
- `data/20news/` - the 20 Newsgroups "bydate" folders
- `data/bbcsport/` - the BBC Sport folders (football, cricket, ...)

A collection can be loaded as a folder (all files in it and its subfolders, sorted, skipping any
`README` file) or as a list file with one document path per line, for example:

```
find data/cranfield/docs -type f | sort > files_cran.txt
find data/20news -type f | sort > files_20news.txt
```

## Running

```
./search
```

| Option | What it does |
|---|---|
| 1. Load Collection | asks for a list file or a folder |
| 2. Build Index | indexes the loaded collection |
| 3. Show Statistics | counts, empty documents, a memory estimate, the top words as text bars |
| 4. Search | ranked search with snippets, see below |
| 5. View Document | a preview and the document's top words as text bars |
| 6. Set Number of Results | K, from 1 to 100 (default 10) |
| 7. Save Report | writes `report.txt` and `report.csv` |
| 8. Save Index / 9. Load Index | saves or loads the index file |
| 10. Fuzzy Search: OFF/ON | see below |
| 11. Evaluate on Cranfield | see below |

## Searching

Results are ranked by TF-IDF: each query word adds `(1 + log(freq)) * log(num_docs / doc_count)` to
every document that contains it, so rare words count for more than common ones, and a word repeated
many times in one document doesn't drown out the other query words. Words found by fuzzy matching count
less the further they are from what you typed: `1 / (1 + edit distance)`, so a word one edit away
counts half. Exact words, phrase words and `prefix*` matches count fully. When one typed word expands to
several index words (`comput*`, or a word with fuzzy matching on), a document only gets the score of
its best-matching variant, not the sum of all of them; the typed words are then added up. Equal scores are listed in
document order. Each result shows a snippet around the first matching word, e.g.
`...reduce dependence on fossil fuels. [Solar] power is widely used.`

Query syntax (words, phrases and prefixes can be mixed in one query):

| You type | Meaning |
|---|---|
| `heat transfer` | documents with any of the words, best matches first |
| `"boundary layer"` | only documents that contain the words next to each other, in this order |
| `comput*` | any word starting with `comput` (at least 2 letters before the `*`) |
| `"boundary layer" heat*` | documents with the phrase, ranked by the phrase and the `heat...` words |

Spelling mistakes: a word that is not in the index is replaced by its closest word (up to 2 letter
edits), and the program says so, for example `No exact match for "boundry", using "boundary"`.
If a whole query finds nothing, it is tried once more with fuzzy matching on every word.

Option 10 turns **Fuzzy Search** ON or OFF (default OFF). When ON, every word also matches all words
up to 2 edits away. This finds more documents but is less precise: on Cranfield it lowers P@10 from
0.156 to 0.028.

Queries that cannot run get a message instead of results: an unclosed `"`, empty quotes `""`,
an empty query, a `*` with no letters before it, or a prefix shorter than 2 letters.

Save Report (option 7) records the query as typed, the index words it was turned into, whether fuzzy
matching was used, the results with snippets, and the last evaluation.

## Evaluation

Option 11 runs every query of a query file with the ranked search and compares the top 10 with the
relevance judgements. Build or load the Cranfield index first, then give the two files when asked:

```
Query file: data/cranfield/raw/cran.qry.xml
Qrels file: data/cranfield/raw/cranqrel.trec.txt
```

It prints mean P@10, R@10, MRR, MAP@10 and NDCG@10, and adds them to the report. Queries are numbered
by their **position** in the file (1-225): the `<num>` values in `cran.qry.xml` have gaps and go up
to 365, while the judgements number the queries 1-225. On Cranfield: P@10 0.156, R@10 0.260,
MRR 0.411, MAP@10 0.149, NDCG@10 0.252.

## Benchmark

```
./bench files_cran.txt data/cranfield/raw/cran.qry.xml data/cranfield/raw/cranqrel.trec.txt
./bench files_20news.txt queries/20news.txt
```

The first times every Cranfield query in each search mode (exact, fuzzy fallback, fuzzy on every
word, prefix, phrase, linear scan without the index) and scores the top 10 against the judgements.
The second has no judgements, so it only times the queries (one per line in `queries/20news.txt`)
and leaves the precision columns empty. Both print a memory estimate for the index and write
`bench_results.csv`; saved copies are in `results/`. Times are CPU time from `clock()`.

## Tests

```
make test && ./search_test
make test_adv && ./test_adv
```

`search_test` checks the tokenizer, linear scan, index, fuzzy/prefix/phrase matching, the query
syntax and its error messages, that indexed search finds exactly the same documents as the linear
scan for "boundary", "pressure" and "heat", and that the Cranfield evaluation gives MRR > 0.3.
It uses `files_sample.txt` and `files_cran.txt` by default, or the list files given on the command line.

## Windows

Build with MinGW-w64 gcc (for example from MSYS2 or WinLibs), not Visual Studio's compiler: folder
loading uses `dirent.h`, which MinGW provides. From a Command Prompt or PowerShell in the project folder:

```
mingw32-make
mingw32-make test
mingw32-make bench
search.exe
search_test.exe
bench.exe files_cran.txt data\cranfield\raw\cran.qry.xml data\cranfield\raw\cranqrel.trec.txt
```

To make a list file on Windows, in a Command Prompt:

```
dir /s /b /a-d /o:n data\cranfield\docs > files_cran.txt
dir /s /b /a-d /o:n data\20news > files_20news.txt
```

or load the folder directly with option 1. `mingw32-make clean` uses `del`, so run it from a
Command Prompt or PowerShell rather than Git Bash.
