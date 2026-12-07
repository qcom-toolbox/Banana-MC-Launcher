/* msa - signing in with a Microsoft account, the way Minecraft: Java Edition
 * launchers do it, and keeping the account between runs.
 *
 *   1. Microsoft (OAuth 2.0 device code: a code to enter at microsoft.com/link
 *      on any device - nothing to type in the launcher), then
 *   2. Xbox Live, 3. XSTS, 4. Minecraft services (login_with_xbox), and
 *   5. the Minecraft profile: the player's real name and UUID.
 *
 * It needs the client ID of an Azure app registration ("Personal Microsoft
 * accounts", public client flows allowed) that Mojang has approved for the
 * Minecraft API: MSA_CLIENT_ID when building (make MSA_CLIENT_ID=...),
 * msa_client_id= in ~/.minecraft/banana-launcher.cfg, or MC_MSA_CLIENT_ID in
 * the environment. README.md: Microsoft accounts. */
#ifndef MCL_MSA_H
#define MCL_MSA_H

typedef struct {
    char      name[17];                 /* the Minecraft player name */
    char      uuid[33];                 /* its UUID, 32 hex digits */
    char      token[4096];              /* the Minecraft access token ("" : signed out) */
    long long expires;                  /* when it ends (Unix time) */
    char      refresh[4096];            /* Microsoft's refresh token: a new one without signing in again */
} mc_auth_t;

typedef struct {
    char      device_code[2048];
    char      user_code[32];            /* what to type at uri, "ABCD-EFGH" */
    char      uri[128];                 /* https://www.microsoft.com/link */
    int       interval;                 /* seconds between polls */
    long long expires;                  /* when the code stops working (Unix time) */
} msa_device_t;

/* the app registration's client ID ("" : none - Microsoft accounts off) */
const char* msa_client_id(void);
void        msa_set_client_id(const char* id);     /* (from the settings file) */

/* 1: a code for the user to enter (shown by the launcher): 0, or -1 (err) */
int msa_device_begin(msa_device_t* d, char* err, int ecap);
/* one look whether the user has entered it: 1 not yet (wait d->interval s),
 * 0 signed in (steps 2-5 done, a filled in), -1 failed or the code expired */
int msa_device_poll(msa_device_t* d, mc_auth_t* a, char* err, int ecap);
/* a fresh Minecraft token (from the refresh token) when the one there ends
 * within the hour; 0 ready, -1 (err: sign in again) */
int msa_ready(mc_auth_t* a, char* err, int ecap);

/* the saved account (~/.minecraft/banana-launcher-account.cfg, only its
 * owner can read it): 0, or -1 (none) */
int  msa_load(const char* root, mc_auth_t* a);
int  msa_save(const char* root, const mc_auth_t* a);
void msa_forget(const char* root, mc_auth_t* a);

/* (for tests: the token exchange after Microsoft's, from its access token) */
int msa_chain(const char* ms_access, mc_auth_t* a, char* err, int ecap);

#endif
