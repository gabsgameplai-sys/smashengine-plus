// brawl_entry.c — the entrance props (brawl_entry.h; research/entrances.md has the per-fighter survey).
#include "brawl_entry.h"


// ref: Fit<Name>Entry.pac of every fighter that has one (brawltool arc): the survey's table. etc_group -1 = the model is in the Entry file.
// hide_from: the frame of the Entry subaction's "Article Visibility ... false" (10 05 02 00 in its other thread, `brawltool ISO script NAME EntryR other`):
// Mario 81 (the sunk pipe's rim stayed on the floor), Donkey Kong and Diddy Kong 41 (the barrel's last pieces), Wario 68 (the bike, as it bursts).
// Claim brawl.entry.prop-hide.
static const BrawlEntryDef kEntry[] = {
    { 0x00, -1, true, false, 81, false, { 0 }, false },    // Mario: WpnMarioDokan (the pipe)
    { 0x01, -1, true, false, 41, false, { 0 }, false },    // Donkey Kong: WpnDiddyDKBarrel
    { 0x03, -1, true, false, -1, false, { 0 }, false },    // Samus: WpnSamusTransportation (her ship)
    { 0x05, -1, true, true, -1, false, { 0 }, false },     // Kirby: WpnKirbyWarpStar (turned: with his own side's clip the star came in on the far side of him)
    { 0x06, 1, true, false, -1, false, { 0 }, false },     // Fox: WpnFoxArwing (Etc group 1), textures in the Entry file
    { 0x07, -1, true, false, -1, false, { 0 }, false },    // Pikachu: WpnPokeTrainerMBall (the Poke Ball)
    { 0x08, -1, true, false, -1, false, { 0 }, false },    // Luigi: WpnMarioDokan
    { 0x09, 0, true, true, -1, false, { 0 }, false },      // Captain Falcon: WpnCaptainBlueFalcon (Etc group 0)
    { 0x0C, 1, true, true, -1, false, { 0 }, false },      // Peach: WpnPeachKassar (Etc group 1; turned: the probe's node places, claim brawl.entry.prop-nodes)
    { 0x0F, -1, true, true, -1, false, { 0 }, false },     // Ice Climbers: WpnPopoCondor (turned: with his own side's clip the condor flew off 40 units from the game's, claim brawl.entry.prop-nodes)
    { 0x13, 1, true, true, -1, false, { 0 }, false },      // Falco: WpnFoxArwing (Etc group 1; turned: his EntryR is not EntryL mirrored, 4-12 units off otherwise, claim brawl.entry.prop-nodes)
    { 0x15, 0, true, true, 68, false, { 0 }, false },      // Wario: ItmWarioBike (Etc group 0)
    { 0x19, -1, true, false, -1, false, { 0 }, false },    // Olimar: WpnPikminDolfin (the Hocotate ship)
    { 0x1A, -1, true, true, -1, false, { 0 }, false },     // Lucas: WpnLucasDoseiTable (turned: the table's bow trails him, the frames of misc_entry_lucas_pikmin / pikmin_lucas)
    { 0x1B, -1, true, false, 41, false, { 0 }, false },    // Diddy Kong: WpnDiddyDKBarrel
    { 0x20, -1, true, true, -1, false, { 0 }, false },     // King Dedede: WpnDededeShrine (turned: its Waddle Dees face the camera, misc_entry_dedede_wolf / wolf_dedede)
    { 0x25, -1, true, false, -1, false, { 0 }, false },    // Jigglypuff: WpnPokeTrainerMBall
    { 0x2C, -1, true, true, -1, false, { 0 }, false },     // Wolf: WpnWolfWolfen (turned: with his own side's clip the Wolfen landed on the far side of him, 20 units off; claim brawl.entry.prop-nodes)
    // Snake: article 16, his own model (costume group 0) playing FitSnakeJ00EntryL / R, shown while he is hidden: his EntryR other thread toggles
    // 0B 02 Visibility and 10 05 Article Visibility 16 in turn (hidden 1..13, 18..30, 38..44, 56..60), the stealth camouflage's flicker
    { 0x2E, 0, true, false, -1, true, { 1, 13, 18, 30, 38, 44, 56, 60 }, true },
    // Meta Knight: article 0, the Dimensional Cape's mantle (costume group 1, claim brawl.metaknight.mantle) playing WpnMetaknightMantleJ00EntryL / R
    // (the Entry file's clips, group 1): his EntryR other thread hides it at frame 0 and shows it at 35. Turned, as the bike: with its own side's clip the
    // cape opened in front of him; the other side's wraps him at 35-40 and spreads behind him from 44 as in the game's frames (land_metaknight_bair port 0,
    // misc_entry_snake_metaknight port 1)
    { 0x16, 1, true, true, -1, true, { 35, 32767 }, false },
};

const BrawlEntryDef *brawl_entry_def(s32 kind)
{
    for (size_t i = 0; i < sizeof kEntry / sizeof *kEntry; i++)
        if (kEntry[i].kind == kind) return &kEntry[i];
    return NULL;
}

bool brawl_entry_prop(const World *w, const Entity *e, BrawlEntryProp *o)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_BRAWL) return false;
    const BrawlExt *x = brawl_cext(e);
    if (x->status != BST_ENTRY) return false;
    const BrawlEntryDef *d = brawl_entry_def(brawl_char(w, e)->base.kind);
    if (!d || !d->shown) return false;
    if (d->hide_from >= 0 && x->frame >= (f32)d->hide_from) return false;
    if (d->show[1] > 0) {
        bool on = false;
        for (int k = 0; k < 8 && d->show[k + 1] > 0; k += 2) on |= x->frame >= (f32)d->show[k] && x->frame < (f32)d->show[k + 1];
        if (!on) return false;
    }
    o->kind = d->kind;
    // (EntryR is the right-hand fighter's, facing left: the probe's port 0 at +60; the Arwing of that clip leaves toward the left)
    // (the two in the fighter's own frame play the other side's clip: Wario's bike runs under him and the Blue Falcon carries Falcon only with
    // EntryL while they play EntryR, and the reverse; with their own clip the bike came in beside him, end on, and the car stood off its driver.
    // Frames of hits_wario_bthrow and sp_captain_boost; Lucas's table and Dedede's shrine the same, misc_entry_lucas_pikmin and the other three; claim brawl.entry.prop)
    o->right = (e->posture.facing < 0.0F) != d->turned;
    o->turned = d->turned;
    o->camo = d->camo;
    o->frame = x->frame;
    o->pos = e->posture.pos;
    // (the prop takes its fighter's model scale, attribute 0xB4, as his other articles do: the probe's node places of Olimar's ship (BRAWL_PROBE_SIMPLE,
    // BRAWL_PROBE_NODES=133:17) are the clip's at 0.95 about his place (TransN's 35 to the side lands at 33.25, Cocpit1N's 4.11 / 9.3 at 3.905 / 8.835);
    // at 1 it stood 5% bigger and 1.75 further out. Claim brawl.entry.prop-scale)
    const f32 sc = brawl_char(w, e)->model_scale;
    o->scale = sc > 0.0F ? sc : 1.0F;
    return true;
}

void brawl_entry_root(const Entity *e, const BrawlEntryProp *p, Mat43 *root)
{
    // (Wario's bike, an item model, takes the fighter's own frame: its path and his hip's agree only so, probe entry_wario_falco; claim brawl.entry.prop)
    const f32 lr = (p->turned ? -(f32)e->posture.facing : (f32)e->posture.facing) * p->scale, s = p->scale;
    *root = (Mat43){ { { 0, 0, lr }, { 0, s, 0 }, { -lr, 0, 0 }, { p->pos.x, p->pos.y, p->pos.z } } };
}
