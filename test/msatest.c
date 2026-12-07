/* msatest - Microsoft account sign-in (src/msa.c) against fake Microsoft,
 * Xbox Live and Minecraft servers: the requests it makes (URLs, bodies,
 * headers) and how it takes their answers - a sign-in, a refresh, and the
 * ways one fails (no Xbox profile, no game, an app ID Mojang did not
 * approve, the code expired), and the saved account.
 *     test/msa.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "banana.h"
#include "../src/msa.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* the fake servers: what they answer, and what they were sent */
static int  pending;                    /* device code: "authorization_pending" this many more times */
static unsigned xsts_err;               /* 0, or the XErr XSTS answers 401 with */
static int  profile_404, login_403;
static char last_body[16384], last_headers[16384], seen[2048];

static void answer(banana_http_resp_t* rs, int status, const char* json) {
    rs->status = status;
    rs->len = strlen(json);
    rs->data = malloc(rs->len + 1);
    memcpy(rs->data, json, rs->len + 1);
}

int banana_http_fetch(const banana_http_req_t* rq, banana_http_resp_t* rs) {
    memset(rs, 0, sizeof(*rs));
    snprintf(last_body, sizeof(last_body), "%s", rq->body ? rq->body : "");
    snprintf(last_headers, sizeof(last_headers), "%s", rq->headers ? rq->headers : "");
    strncat(seen, strstr(rq->url, "devicecode") ? "D" : strstr(rq->url, "/token") ? "T" : strstr(rq->url, "user.auth") ? "X"
                  : strstr(rq->url, "xsts") ? "S" : strstr(rq->url, "login_with_xbox") ? "M" : strstr(rq->url, "profile") ? "P" : "?",
            sizeof(seen) - strlen(seen) - 1);
    if (strstr(rq->url, "/devicecode")) {
        CHECK(strstr(rq->body, "client_id=test-client%2B1") && strstr(rq->body, "scope=XboxLive.signin+offline_access"),
              "device code request: %s", rq->body);
        CHECK(rq->content_type && !strcmp(rq->content_type, "application/x-www-form-urlencoded"), "a form");
        answer(rs, 200, "{\"device_code\":\"DEV-CODE\",\"user_code\":\"ABCD-EFGH\",\"verification_uri\":\"https://www.microsoft.com/link\","
                        "\"expires_in\":900,\"interval\":5}");
    } else if (strstr(rq->url, "/oauth2/v2.0/token")) {
        if (strstr(rq->body, "device_code")) {
            CHECK(strstr(rq->body, "grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code") &&
                  strstr(rq->body, "device_code=DEV-CODE"), "device token request: %s", rq->body);
            if (pending > 0) { pending--; answer(rs, 400, "{\"error\":\"authorization_pending\"}"); return 0; }
        } else {
            CHECK(strstr(rq->body, "grant_type=refresh_token") && strstr(rq->body, "refresh_token=OLD%2FREFRESH%3D"),
                  "refresh request: %s", rq->body);
        }
        answer(rs, 200, "{\"access_token\":\"MS-ACCESS\",\"refresh_token\":\"NEW-REFRESH\",\"expires_in\":3600}");
    } else if (strstr(rq->url, "user.auth.xboxlive.com")) {
        CHECK(strstr(rq->body, "\"RpsTicket\":\"d=MS-ACCESS\"") && strstr(rq->body, "\"RelyingParty\":\"http://auth.xboxlive.com\""),
              "Xbox Live request: %s", rq->body);
        answer(rs, 200, "{\"Token\":\"XBL-TOKEN\",\"DisplayClaims\":{\"xui\":[{\"uhs\":\"USERHASH\"}]}}");
    } else if (strstr(rq->url, "xsts.auth.xboxlive.com")) {
        CHECK(strstr(rq->body, "\"UserTokens\":[\"XBL-TOKEN\"]") && strstr(rq->body, "rp://api.minecraftservices.com/"),
              "XSTS request: %s", rq->body);
        if (xsts_err) { char b[128]; snprintf(b, sizeof(b), "{\"XErr\":%u,\"Message\":\"\"}", xsts_err); answer(rs, 401, b); return 0; }
        answer(rs, 200, "{\"Token\":\"XSTS-TOKEN\",\"DisplayClaims\":{\"xui\":[{\"uhs\":\"USERHASH\"}]}}");
    } else if (strstr(rq->url, "login_with_xbox")) {
        CHECK(!strcmp(rq->body, "{\"identityToken\":\"XBL3.0 x=USERHASH;XSTS-TOKEN\"}"), "Minecraft request: %s", rq->body);
        if (login_403) { answer(rs, 403, "{\"errorMessage\":\"Invalid app registration, see https://aka.ms/AppRegInfo\"}"); return 0; }
        answer(rs, 200, "{\"username\":\"x\",\"access_token\":\"MC-TOKEN\",\"expires_in\":86400}");
    } else if (strstr(rq->url, "/minecraft/profile")) {
        CHECK(strstr(rq->headers, "Authorization: Bearer MC-TOKEN"), "profile with the token: %s", rq->headers);
        if (profile_404) { answer(rs, 404, "{\"error\":\"NOT_FOUND\"}"); return 0; }
        answer(rs, 200, "{\"id\":\"0123456789abcdef0123456789abcdef\",\"name\":\"BananaSteve\",\"skins\":[]}");
    } else {
        snprintf(rs->err, sizeof(rs->err), "no such fake server: %s", rq->url);
        return -1;
    }
    return 0;
}

int main(void) {
    char err[300];
    mc_auth_t a;
    msa_device_t d;
    memset(&a, 0, sizeof(a));

    /* no client ID: said, nothing sent */
    msa_set_client_id("");
    unsetenv("MC_MSA_CLIENT_ID");
    seen[0] = 0;
    CHECK(msa_device_begin(&d, err, sizeof(err)) == -1 && strstr(err, "client ID") && !seen[0], "no client ID: %s", err);

    /* a sign-in: the code, twice "not yet", then the whole chain */
    msa_set_client_id("test-client+1");
    seen[0] = 0;
    CHECK(msa_device_begin(&d, err, sizeof(err)) == 0, "device code: %s", err);
    CHECK(!strcmp(d.user_code, "ABCD-EFGH") && !strcmp(d.uri, "https://www.microsoft.com/link") && d.interval == 5,
          "the code to show: %s at %s every %d s", d.user_code, d.uri, d.interval);
    pending = 2;
    CHECK(msa_device_poll(&d, &a, err, sizeof(err)) == 1, "not entered yet");
    CHECK(msa_device_poll(&d, &a, err, sizeof(err)) == 1, "not entered yet (2)");
    CHECK(msa_device_poll(&d, &a, err, sizeof(err)) == 0, "signed in: %s", err);
    CHECK(!strcmp(seen, "DTTTXSMP"), "the exchanges in order: %s", seen);
    CHECK(!strcmp(a.name, "BananaSteve") && !strcmp(a.uuid, "0123456789abcdef0123456789abcdef") && !strcmp(a.token, "MC-TOKEN") &&
          !strcmp(a.refresh, "NEW-REFRESH") && a.expires > (long long)time(NULL) + 80000, "the account: %s %s", a.name, a.uuid);

    /* still fresh: nothing sent; ending within the hour: a refresh */
    seen[0] = 0;
    CHECK(msa_ready(&a, err, sizeof(err)) == 0 && !seen[0], "a fresh token is used as it is (%s)", seen);
    a.expires = (long long)time(NULL) + 600;
    snprintf(a.refresh, sizeof(a.refresh), "OLD/REFRESH=");
    snprintf(a.token, sizeof(a.token), "STALE");
    CHECK(msa_ready(&a, err, sizeof(err)) == 0 && !strcmp(seen, "TXSMP") && !strcmp(a.token, "MC-TOKEN") && !strcmp(a.refresh, "NEW-REFRESH"),
          "refreshed: %s (%s)", seen, err);

    /* saved and read back */
    const char* dir = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
    mc_auth_t b;
    CHECK(msa_save(dir, &a) == 0 && msa_load(dir, &b) == 0 && !strcmp(b.name, a.name) && !strcmp(b.token, a.token) &&
          !strcmp(b.refresh, a.refresh) && b.expires == a.expires, "saved and loaded");
    msa_forget(dir, &b);
    CHECK(msa_load(dir, &b) == -1 && !b.refresh[0], "signed out: forgotten");

    /* what goes wrong, said in words */
    mc_auth_t c = a;
    xsts_err = 2148916233u;
    CHECK(msa_chain("MS-ACCESS", &c, err, sizeof(err)) == -1 && strstr(err, "no Xbox profile"), "no Xbox profile: %s", err);
    xsts_err = 2148916238u;
    CHECK(msa_chain("MS-ACCESS", &c, err, sizeof(err)) == -1 && strstr(err, "child account"), "a child account: %s", err);
    xsts_err = 0;
    login_403 = 1;
    CHECK(msa_chain("MS-ACCESS", &c, err, sizeof(err)) == -1 && strstr(err, "app ID"), "an app ID not approved: %s", err);
    login_403 = 0;
    profile_404 = 1;
    c.token[0] = 'x';
    CHECK(msa_chain("MS-ACCESS", &c, err, sizeof(err)) == -1 && strstr(err, "does not own") && !c.token[0], "no game: %s", err);
    profile_404 = 0;
    d.expires = (long long)time(NULL) - 1;
    CHECK(msa_device_poll(&d, &c, err, sizeof(err)) == -1 && strstr(err, "expired"), "an expired code: %s", err);

    printf("msatest: %d checks, %s\n", checks, fails ? "FAILED" : "all passed");
    return fails != 0;
}
