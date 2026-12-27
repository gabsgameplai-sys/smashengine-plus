// libjobs.h — the app's side of the game library (library.h): its list file in the per-user pref
// directory, its jobs on the background importer, and the content following the library.
//
// libjobs_init loads the list (before gamedata_open, so the library is gamedata's default source).
// libjobs_attach hands the library's jobs to the importer (lock domain SM_LOCK_LIBRARY_JOBS). Once a frame,
// after library_poll, libjobs_frame takes a finished import's content change: a local session gets the
// reassembled content scheduled (fsession_schedule_content: in effect at its next character-select tick, never
// mid-match); a netplay session keeps the content its room agreed on (netplay.h: a new game
// is for the next room); the app's own content (what the next session starts with) is replaced once no session
// runs. A local session's contents stay alive for the program (a rewind may step an older one).
#pragma once
#include "assetcache.h"
#include "fsession.h"

typedef struct Importer Importer;

// list: the library's list file (NULL: library.txt in the per-user pref directory; tools and tests name another).
void libjobs_init(const Manifest *m, const char *list);
void libjobs_attach(Importer *imp);
// Returns true on the frame the app's `content` was replaced (no session running).
bool libjobs_frame(FSession *local, bool netplay, SessionContent *content, AssetCache *cache, const Manifest *m);
void libjobs_shutdown(void);
