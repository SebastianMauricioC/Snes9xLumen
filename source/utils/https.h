/****************************************************************************
 * Snes9x Lumen
 *
 * https.h
 *
 * Minimal HTTPS client (BearSSL over libogc sockets) to download covers.
 ***************************************************************************/

#ifndef _HTTPS_H_
#define _HTTPS_H_

#include <gctypes.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Called while the body arrives: total is 0 when the length is unknown.
 * Return non-zero to cancel the download. */
typedef int (*https_progress)(u32 received, u32 total, void *arg);

/* Errors (negative results of https_get) */
#define HTTPS_ERR_DNS       -1   /* the host name could not be resolved */
#define HTTPS_ERR_CONNECT   -2
#define HTTPS_ERR_TLS       -3   /* handshake or certificate failure */
#define HTTPS_ERR_IO        -4   /* connection lost or timed out */
#define HTTPS_ERR_PROTOCOL  -5   /* not a valid HTTP response */
#define HTTPS_ERR_TOO_BIG   -6   /* larger than maxlen */
#define HTTPS_ERR_MEMORY    -7
#define HTTPS_ERR_CANCELLED -8

/* GET https://host/path. On success returns the HTTP status (200, 404...)
 * and, when the status is 200, the body in *body (malloc'ed in MEM2 by the
 * caller's allocator: free it with https_free) and its length in *len.
 * The network must already be initialized. */
int https_get(const char *host, const char *path, u8 **body, u32 *len, u32 maxlen,
              https_progress progress, void *arg);
/* GET or POST (postData NULL: no body). With errorBody, the body is also
 * returned for non-200 statuses (an API answering errors as JSON). One request
 * at a time: calls from several threads wait for each other. */
int https_request(const char *method, const char *host, const char *path,
              const char *contentType, const char *postData, bool errorBody,
              u8 **body, u32 *len, u32 maxlen, https_progress progress, void *arg);
/* Creates the lock; called once at startup (also done on the first request). */
void https_init(void);
/* The User-Agent header (default "Snes9xLumen"); the string must stay valid. */
void https_set_user_agent(const char *ua);
void https_free(u8 *body);

/* The last BearSSL error code (for diagnostics), 0 if none. */
int https_last_tls_error(void);
/* The socket call that failed last ("recv -54"...), empty if none. */
const char *https_last_io_error(void);

#ifdef __cplusplus
}
#endif

#endif
