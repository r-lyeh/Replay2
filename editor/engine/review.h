// review.h: games have authors, changes are proposals, admins review them (Replay's runtime/review.lua, for worlds as
// folders): signed with Ed25519 (Monocypher's, editor/engine/3rd/monocypher), proposals travelling as files.
//
// A world's review folder sits beside it: games/Pong/ -> games/Pong.review/
//   game.review             { name, authors: [ pk hex ], version, history: [ hash... ], need: 1, sig }
//   versions/<hash>/        the world as it was at that version (its files)
//   proposals/<from>-<to>.json5
//     { name, from, to, note, author: pk hex, sig, files: { "objects/a/x.json5": base64 | null (gone) },
//       reviews: [ { by: pk hex, verdict: "accept" | "reject", note, sig } ] }
//
// A version: the first 32 hex digits of the SHA-512 of the world's files (by path; CR LF read as LF; names
// starting with "." left out). What's signed:
//   "replay authors <name> <pk>,<pk>..."                       the authors (game.review's sig)
//   "replay propose <name> <from> <to> <note hash>"            a proposal (its files: checked by their result, to)
//   "replay review <name> <from> <to> <verdict> <note hash>"   a review
// Your key: replay.key beside the editor (a seed, hex), made only when asked (review_make_key). An admin: a key in
// admins.txt beside the editor (a pk hex a line) or REPLAY_ADMINS (pks, commas); never one of the game's authors.
// A proposal with `need` accepts from such admins is accepted: review_update takes it over the version you have.
// Nothing here writes unless asked: review_author, review_propose, review_review, review_update, review_make_key.
#pragma once
#include <stdbool.h>

bool review_key(char pk_hex[65]);                     // your public key (false: no replay.key yet)
bool review_make_key(char pk_hex[65], char *err, int errcap);   // a new key, in replay.key (false: there already / can't)
bool review_is_admin(const char *pk_hex);
void review_dir_of(const char *world_dir, char *out, int cap);  // games/Pong -> games/Pong.review
bool review_version(const char *world_dir, char out[33], int *nfiles);   // the world's version now
// what changed from the accepted version's files to the world's now: a line a file, "+ path", "~ path", "- path"
// (malloc'd; NULL: nothing, or no accepted version). n: how many
char *review_changes(const char *world_dir, int *n);
bool review_author(const char *world_dir, char *err, int errcap);           // the first version: you its author
bool review_propose(const char *world_dir, const char *note, char *out_file, int outcap, char *err, int errcap);
bool review_review(const char *world_dir, const char *proposal, bool accept, const char *note, char *err, int errcap);
bool review_update(const char *world_dir, char *err, int errcap);           // the accepted proposal from your version, taken
// a proposal's state for the panel: its sig good, accepted (its accepts by admins >= need), rejected (an admin's
// reject and no accept enough), the accepts, the rejects. false: can't read it
typedef struct review_status { bool sig_ok, accepted, rejected, mine, can_review, from_here; int accepts, rejects; } review_status;
bool review_status_of(const char *world_dir, const char *proposal, review_status *st);
bool review_authors_ok(const char *world_dir);       // game.review's sig good (by its first author)
bool review_random(void *bytes, size_t n);   // the system's random numbers (keys, passwords). false: none
