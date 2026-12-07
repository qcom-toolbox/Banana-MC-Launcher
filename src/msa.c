/* msa - Microsoft account sign-in for Minecraft: Java Edition (msa.h).
 *
 * The exchanges, in order (as documented by wiki.vg / minecraft.wiki,
 * "Microsoft authentication scheme"):
 *   device code   POST login.microsoftonline.com/consumers/oauth2/v2.0/devicecode
 *   token         POST login.microsoftonline.com/consumers/oauth2/v2.0/token
 *   Xbox Live     POST user.auth.xboxlive.com/user/authenticate   (RPS ticket "d=<token>")
 *   XSTS          POST xsts.auth.xboxlive.com/xsts/authorize      (for rp://api.minecraftservices.com/)
 *   Minecraft     POST api.minecraftservices.com/authentication/login_with_xbox
 *   profile       GET  api.minecraftservices.com/minecraft/profile (name, UUID; 404: no game)
 * Tokens never go to the log. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <banana.h>
#include "json.h"
#include "msa.h"

#define MS_DEVICE  "https://login.microsoftonline.com/consumers/oauth2/v2.0/devicecode"
#define MS_TOKEN   "https://login.microsoftonline.com/consumers/oauth2/v2.0/token"
#define XBL_AUTH   "https://user.auth.xboxlive.com/user/authenticate"
#define XSTS_AUTH  "https://xsts.auth.xboxlive.com/xsts/authorize"
#define MC_LOGIN   "https://api.minecraftservices.com/authentication/login_with_xbox"
#define MC_PROFILE "https://api.minecraftservices.com/minecraft/profile"
#define SCOPE      "XboxLive.signin offline_access"

#ifndef MSA_CLIENT_ID
#define MSA_CLIENT_ID ""
#endif

static char g_client[128];

const char* msa_client_id(void) {
    const char* e = getenv("MC_MSA_CLIENT_ID");
    if (e && e[0]) return e;
    return g_client[0] ? g_client : MSA_CLIENT_ID;
}

void msa_set_client_id(const char* id) { snprintf(g_client, sizeof(g_client), "%s", id ? id : ""); }

/* ── HTTP ──────────────────────────────────────────────────────────── */

/* application/x-www-form-urlencoded */
static void urlenc(char* out, size_t cap, const char* s) {
    static const char hex[] = "0123456789ABCDEF";
    size_t o = 0;
    for (; *s && o + 4 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = (char)c;
        else if (c == ' ') out[o++] = '+';
        else { out[o++] = '%'; out[o++] = hex[c >> 4]; out[o++] = hex[c & 15]; }
    }
    out[o] = 0;
}

/* a JSON string's contents (tokens are base64url, but to be safe) */
static void jesc(char* out, size_t cap, const char* s) {
    size_t o = 0;
    for (; *s && o + 7 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20) o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c);
        else out[o++] = (char)c;
    }
    out[o] = 0;
}

/* a request: the HTTP status and the answer parsed (*out, json_free it; NULL
 * if it is not JSON), or -1 (err) */
static int request(const char* method, const char* url, const char* type, const char* body, const char* headers,
                   jv** out, char* err, int ecap) {
    banana_http_req_t rq;
    banana_http_resp_t rs;
    memset(&rq, 0, sizeof(rq));
    rq.method = method;
    rq.url = url;
    rq.headers = headers;
    rq.body = body;
    rq.body_len = body ? strlen(body) : 0;
    rq.content_type = type;
    rq.timeout_ms = 30000;
    *out = NULL;
    if (banana_http_fetch(&rq, &rs) != 0) {
        snprintf(err, (size_t)ecap, "%s: %s", url, rs.err[0] ? rs.err : "no answer (network?)");
        return -1;
    }
    char perr[64];
    if (rs.data && rs.len) *out = json_parse(rs.data, rs.len, perr, sizeof(perr));
    free(rs.data);
    return rs.status;
}

static long long now(void) { return (long long)time(NULL); }

/* ── 1. Microsoft: the device code ──────────────────────────────────── */

int msa_device_begin(msa_device_t* d, char* err, int ecap) {
    memset(d, 0, sizeof(*d));
    const char* cid = msa_client_id();
    if (!cid[0]) {
        snprintf(err, (size_t)ecap, "no Microsoft app client ID set (msa_client_id in banana-launcher.cfg - see the README)");
        return -1;
    }
    char ec[160], sc[96], body[400];
    urlenc(ec, sizeof(ec), cid);
    urlenc(sc, sizeof(sc), SCOPE);
    snprintf(body, sizeof(body), "client_id=%s&scope=%s", ec, sc);
    jv* j;
    int st = request("POST", MS_DEVICE, "application/x-www-form-urlencoded", body, "Accept: application/json\r\n", &j, err, ecap);
    if (st < 0) return -1;
    const char* dc = jstr(j, "device_code"), *uc = jstr(j, "user_code"), *uri = jstr(j, "verification_uri");
    if (st != 200 || !dc || !uc || !uri) {
        const char* e = jstr(j, "error_description");
        snprintf(err, (size_t)ecap, "Microsoft refused the sign-in (HTTP %d): %.180s", st, e ? e : jstr(j, "error") ? jstr(j, "error") : "no details");
        json_free(j);
        return -1;
    }
    snprintf(d->device_code, sizeof(d->device_code), "%s", dc);
    snprintf(d->user_code, sizeof(d->user_code), "%s", uc);
    snprintf(d->uri, sizeof(d->uri), "%s", uri);
    d->interval = (int)jnum(j, "interval", 5);
    if (d->interval < 1) d->interval = 5;
    d->expires = now() + (long long)jnum(j, "expires_in", 900);
    json_free(j);
    return 0;
}

/* Microsoft's token endpoint (a device code or a refresh token): its access
 * token into ms (cap), the refresh token into a->refresh. 0; 1 not yet; -1 */
static int ms_token(const char* grant_body, char* ms, size_t cap, mc_auth_t* a, char* err, int ecap) {
    jv* j;
    int st = request("POST", MS_TOKEN, "application/x-www-form-urlencoded", grant_body, "Accept: application/json\r\n", &j, err, ecap);
    if (st < 0) return -1;
    const char* e = jstr(j, "error");
    if (st == 400 && e && (!strcmp(e, "authorization_pending") || !strcmp(e, "slow_down"))) { json_free(j); return 1; }
    const char* at = jstr(j, "access_token");
    if (st != 200 || !at) {
        if (e && !strcmp(e, "expired_token")) snprintf(err, (size_t)ecap, "the code expired - sign in again");
        else if (e && !strcmp(e, "authorization_declined")) snprintf(err, (size_t)ecap, "the sign-in was declined");
        else if (e && !strcmp(e, "invalid_grant")) snprintf(err, (size_t)ecap, "the saved sign-in is no longer valid - sign in again");
        else {
            const char* d = jstr(j, "error_description");
            snprintf(err, (size_t)ecap, "Microsoft sign-in failed (HTTP %d): %.180s", st, d ? d : e ? e : "no details");
        }
        json_free(j);
        return -1;
    }
    snprintf(ms, cap, "%s", at);
    const char* rt = jstr(j, "refresh_token");
    if (rt) snprintf(a->refresh, sizeof(a->refresh), "%s", rt);
    json_free(j);
    return 0;
}

int msa_device_poll(msa_device_t* d, mc_auth_t* a, char* err, int ecap) {
    if (now() > d->expires) { snprintf(err, (size_t)ecap, "the code expired - sign in again"); return -1; }
    char ec[160], dc[3 * sizeof(d->device_code)], body[sizeof(dc) + 400];
    urlenc(ec, sizeof(ec), msa_client_id());
    urlenc(dc, sizeof(dc), d->device_code);
    snprintf(body, sizeof(body), "grant_type=urn%%3Aietf%%3Aparams%%3Aoauth%%3Agrant-type%%3Adevice_code&client_id=%s&device_code=%s", ec, dc);
    static char ms[8192];
    int r = ms_token(body, ms, sizeof(ms), a, err, ecap);
    if (r) return r;
    return msa_chain(ms, a, err, ecap);
}

/* ── 2-5. Xbox Live, XSTS, Minecraft, the profile ──────────────────── */

static const char* xerr_text(double x) {
    long long c = (long long)x;
    switch (c) {
    case 2148916227LL: return "this Xbox account is banned";
    case 2148916229LL: return "this account is not allowed online play (Xbox parental settings)";
    case 2148916233LL: return "this Microsoft account has no Xbox profile yet: sign in once at xbox.com, then here again";
    case 2148916234LL: return "this account has not accepted the Xbox terms: sign in at xbox.com first";
    case 2148916235LL: return "Xbox Live is not available in your country";
    case 2148916236LL: case 2148916237LL: return "this account needs adult verification on xbox.com";
    case 2148916238LL: return "a child account: an adult must add it to a Microsoft family first";
    default: return NULL;
    }
}

int msa_chain(const char* ms_access, mc_auth_t* a, char* err, int ecap) {
    static char body[12288], tok[8192], xsts[8192], esc[8192];
    char uhs[64] = "";
    jv* j;
    /* 2. Xbox Live */
    jesc(esc, sizeof(esc), ms_access);
    snprintf(body, sizeof(body),
             "{\"Properties\":{\"AuthMethod\":\"RPS\",\"SiteName\":\"user.auth.xboxlive.com\",\"RpsTicket\":\"d=%s\"},"
             "\"RelyingParty\":\"http://auth.xboxlive.com\",\"TokenType\":\"JWT\"}", esc);
    int st = request("POST", XBL_AUTH, "application/json", body, "Accept: application/json\r\n", &j, err, ecap);
    if (st < 0) return -1;
    const char* t = jstr(j, "Token");
    const char* u = jstr(jat(jget(jget(j, "DisplayClaims"), "xui"), 0), "uhs");
    if (st != 200 || !t || !u) { snprintf(err, (size_t)ecap, "Xbox Live sign-in failed (HTTP %d)", st); json_free(j); return -1; }
    snprintf(tok, sizeof(tok), "%s", t);
    snprintf(uhs, sizeof(uhs), "%s", u);
    json_free(j);
    /* 3. XSTS, for Minecraft's services */
    jesc(esc, sizeof(esc), tok);
    snprintf(body, sizeof(body),
             "{\"Properties\":{\"SandboxId\":\"RETAIL\",\"UserTokens\":[\"%s\"]},"
             "\"RelyingParty\":\"rp://api.minecraftservices.com/\",\"TokenType\":\"JWT\"}", esc);
    st = request("POST", XSTS_AUTH, "application/json", body, "Accept: application/json\r\n", &j, err, ecap);
    if (st < 0) return -1;
    t = jstr(j, "Token");
    if (st != 200 || !t) {
        const char* why = st == 401 ? xerr_text(jnum(j, "XErr", 0)) : NULL;
        if (why) snprintf(err, (size_t)ecap, "%s", why);
        else snprintf(err, (size_t)ecap, "Xbox (XSTS) sign-in failed (HTTP %d, XErr %.0f)", st, jnum(j, "XErr", 0));
        json_free(j);
        return -1;
    }
    snprintf(xsts, sizeof(xsts), "%s", t);
    json_free(j);
    /* 4. Minecraft */
    char id[sizeof(xsts) + 128];
    snprintf(id, sizeof(id), "XBL3.0 x=%s;%s", uhs, xsts);
    jesc(esc, sizeof(esc), id);
    snprintf(body, sizeof(body), "{\"identityToken\":\"%s\"}", esc);
    st = request("POST", MC_LOGIN, "application/json", body, "Accept: application/json\r\n", &j, err, ecap);
    if (st < 0) return -1;
    t = jstr(j, "access_token");
    if (st != 200 || !t) {
        const char* m = jstr(j, "errorMessage") ? jstr(j, "errorMessage") : jstr(j, "error");
        if (st == 403 || (m && strstr(m, "app registration")))
            snprintf(err, (size_t)ecap, "Minecraft refused this launcher's app ID (not approved by Mojang for the Minecraft API - "
                     "see the README: Microsoft accounts)");
        else snprintf(err, (size_t)ecap, "Minecraft sign-in failed (HTTP %d): %.150s", st, m ? m : "no details");
        json_free(j);
        return -1;
    }
    snprintf(a->token, sizeof(a->token), "%s", t);
    a->expires = now() + (long long)jnum(j, "expires_in", 86400);
    json_free(j);
    /* 5. the profile: the name and UUID (none: the account does not own the game) */
    char hdr[sizeof(a->token) + 64];
    snprintf(hdr, sizeof(hdr), "Authorization: Bearer %s\r\nAccept: application/json\r\n", a->token);
    st = request("GET", MC_PROFILE, NULL, NULL, hdr, &j, err, ecap);
    if (st < 0) { a->token[0] = 0; return -1; }
    const char* name = jstr(j, "name"), *uuid = jstr(j, "id");
    if (st == 404 || st != 200 || !name || !uuid || strlen(uuid) != 32) {
        snprintf(err, (size_t)ecap, st == 404 ? "this Microsoft account does not own Minecraft: Java Edition"
                                              : "the Minecraft profile could not be read (HTTP %d)", st);
        a->token[0] = 0;
        json_free(j);
        return -1;
    }
    snprintf(a->name, sizeof(a->name), "%s", name);
    snprintf(a->uuid, sizeof(a->uuid), "%s", uuid);
    json_free(j);
    return 0;
}

int msa_ready(mc_auth_t* a, char* err, int ecap) {
    if (a->token[0] && a->expires > now() + 3600) return 0;
    if (!a->refresh[0]) { snprintf(err, (size_t)ecap, "signed out - sign in with Microsoft again"); return -1; }
    if (!msa_client_id()[0]) { snprintf(err, (size_t)ecap, "no Microsoft app client ID set (see the README)"); return -1; }
    char ec[160], sc[96];
    static char rt[3 * sizeof(a->refresh)], body[sizeof(rt) + 400], ms[8192];
    urlenc(ec, sizeof(ec), msa_client_id());
    urlenc(sc, sizeof(sc), SCOPE);
    urlenc(rt, sizeof(rt), a->refresh);
    snprintf(body, sizeof(body), "grant_type=refresh_token&client_id=%s&scope=%s&refresh_token=%s", ec, sc, rt);
    int r = ms_token(body, ms, sizeof(ms), a, err, ecap);
    if (r) { if (r > 0) snprintf(err, (size_t)ecap, "Microsoft did not answer the refresh"); return -1; }
    return msa_chain(ms, a, err, ecap);
}

/* ── the saved account ─────────────────────────────────────────────── */

static void acct_path(const char* root, char* p, size_t cap) { snprintf(p, cap, "%s/banana-launcher-account.cfg", root); }

int msa_load(const char* root, mc_auth_t* a) {
    memset(a, 0, sizeof(*a));
    char p[400];
    acct_path(root, p, sizeof(p));
    FILE* f = fopen(p, "r");
    if (!f) return -1;
    static char line[8400];
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        char* v = strchr(line, '=');
        if (!v) continue;
        *v++ = 0;
        if (!strcmp(line, "name")) snprintf(a->name, sizeof(a->name), "%s", v);
        else if (!strcmp(line, "uuid")) snprintf(a->uuid, sizeof(a->uuid), "%s", v);
        else if (!strcmp(line, "token")) snprintf(a->token, sizeof(a->token), "%s", v);
        else if (!strcmp(line, "expires")) a->expires = atoll(v);
        else if (!strcmp(line, "refresh")) snprintf(a->refresh, sizeof(a->refresh), "%s", v);
    }
    fclose(f);
    return a->refresh[0] && a->name[0] ? 0 : -1;
}

int msa_save(const char* root, const mc_auth_t* a) {
    char p[400];
    acct_path(root, p, sizeof(p));
    FILE* f = fopen(p, "w");
    if (!f) return -1;
    chmod(p, 0600);                                   /* (tokens: its owner only) */
    fprintf(f, "name=%s\nuuid=%s\ntoken=%s\nexpires=%lld\nrefresh=%s\n", a->name, a->uuid, a->token, a->expires, a->refresh);
    fclose(f);
    return 0;
}

void msa_forget(const char* root, mc_auth_t* a) {
    char p[400];
    acct_path(root, p, sizeof(p));
    remove(p);
    memset(a, 0, sizeof(*a));
}
