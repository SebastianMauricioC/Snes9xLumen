/****************************************************************************
 * Snes9x Lumen
 *
 * https.cpp
 *
 * Minimal HTTPS client to download covers: one GET at a time, BearSSL for
 * TLS 1.2 (certificates checked against https_roots.h), libogc sockets with
 * timeouts. Bodies go to the MEM2 heap.
 ***************************************************************************/

#ifdef HW_RVL

#include <gccore.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <errno.h>
#include <unistd.h>
#include <bearssl.h>

#include "https.h"
#include "https_roots.h"
#include "../mem2.h"

#define TIMEOUT_MS      15000   /* no data for this long: give up */
#define HEADER_MAX      8192

static unsigned char iobuf[BR_SSL_BUFSIZE_BIDI];
static br_ssl_client_context sc;
static br_x509_minimal_context xc;
static int lastTlsError = 0;
static const char *userAgent = "Snes9xLumen";
static mutex_t httpsLock = LWP_MUTEX_NULL;   // one request at a time: the TLS buffers are shared

void https_init(void)
{
	if(httpsLock == LWP_MUTEX_NULL)
		LWP_MutexInit(&httpsLock, false);
}

void https_set_user_agent(const char *ua)
{
	userAgent = ua;
}
static char lastIoError[48] = "";   // the socket call that failed, for reports

const char *https_last_io_error(void)
{
	return lastIoError;
}

int https_last_tls_error(void)
{
	return lastTlsError;
}

void https_free(u8 *body)
{
	if(body)
		mem2_free(body);
}

/* socket callbacks for br_sslio. The socket is non-blocking (net_poll does
 * not wait under Dolphin): wait here, up to TIMEOUT_MS without progress. */
static int sock_read(void *ctx, unsigned char *buf, size_t len)
{
	s32 fd = *(s32 *)ctx;
	u64 start = gettime();
	while(1)
	{
		s32 r = net_recv(fd, buf, len > 32768 ? 32768 : len, 0);
		if(r > 0)
			return r;
		if(r == 0 || (r != -EAGAIN && r != -EWOULDBLOCK))
		{
			snprintf(lastIoError, sizeof(lastIoError), "recv %d", (int)r);
			return -1;
		}
		if(diff_msec(start, gettime()) > TIMEOUT_MS)
		{
			snprintf(lastIoError, sizeof(lastIoError), "recv timeout");
			return -1;
		}
		usleep(2000);
	}
}

static int sock_write(void *ctx, const unsigned char *buf, size_t len)
{
	s32 fd = *(s32 *)ctx;
	u64 start = gettime();
	while(1)
	{
		s32 r = net_send(fd, buf, len > 32768 ? 32768 : len, 0);
		if(r > 0)
			return r;
		if(r == 0 || (r != -EAGAIN && r != -EWOULDBLOCK))
		{
			snprintf(lastIoError, sizeof(lastIoError), "send %d", (int)r);
			return -1;
		}
		if(diff_msec(start, gettime()) > TIMEOUT_MS)
		{
			snprintf(lastIoError, sizeof(lastIoError), "send timeout");
			return -1;
		}
		usleep(2000);
	}
}

/* Entropy for BearSSL's PRNG: the time base sampled around network calls
 * (IPC latency jitter), the clock and a few addresses, hashed. Covers are
 * public data: this only has to make the TLS session keys unpredictable. */
static void inject_entropy(void)
{
	br_sha256_context h;
	unsigned char seed[32];
	br_sha256_init(&h);
	for(int i = 0; i < 64; i++)
	{
		u64 t = gettime();
		br_sha256_update(&h, &t, sizeof(t));
		net_gethostip();   /* an IPC round trip: its duration varies */
	}
	time_t now = time(NULL);
	void *addr = &h;
	br_sha256_update(&h, &now, sizeof(now));
	br_sha256_update(&h, &addr, sizeof(addr));
	br_sha256_out(&h, seed);
	br_ssl_engine_inject_entropy(&sc.eng, seed, sizeof(seed));
}

static int connect_host(const char *host, s32 *out)
{
	struct hostent *he = net_gethostbyname(host);
	if(!he || !he->h_addr_list || !he->h_addr_list[0])
		return HTTPS_ERR_DNS;

	s32 fd = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
	if(fd < 0)
		return HTTPS_ERR_CONNECT;

	struct sockaddr_in sa;
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_port = htons(443);
	memcpy(&sa.sin_addr, he->h_addr_list[0], sizeof(sa.sin_addr));
	if(net_connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0)
	{
		net_close(fd);
		return HTTPS_ERR_CONNECT;
	}
	u32 nonblocking = 1;
	net_ioctl(fd, FIONBIO, &nonblocking);
	*out = fd;
	return 0;
}

/* reads up to the end of the headers; returns their length or an error */
static int read_headers(br_sslio_context *io, char *buf, int max)
{
	int n = 0;
	while(n < max - 1)
	{
		if(br_sslio_read(io, buf + n, 1) != 1)
			return HTTPS_ERR_IO;
		n++;
		if(n >= 4 && memcmp(buf + n - 4, "\r\n\r\n", 4) == 0)
		{
			buf[n] = 0;
			return n;
		}
	}
	return HTTPS_ERR_PROTOCOL;
}

static const char *find_header(const char *headers, const char *name)
{
	size_t l = strlen(name);
	const char *p = strstr(headers, "\r\n");
	while(p && p[2])
	{
		p += 2;
		if(strncasecmp(p, name, l) == 0 && p[l] == ':')
		{
			p += l + 1;
			while(*p == ' ')
				p++;
			return p;
		}
		p = strstr(p, "\r\n");
	}
	return NULL;
}

static int read_exact(br_sslio_context *io, u8 *dst, u32 len, u32 *received, u32 total,
                      https_progress progress, void *arg)
{
	while(len > 0)
	{
		int r = br_sslio_read(io, dst, len > 16384 ? 16384 : len);
		if(r <= 0)
			return HTTPS_ERR_IO;
		dst += r;
		len -= r;
		*received += r;
		if(progress && progress(*received, total, arg))
			return HTTPS_ERR_CANCELLED;
	}
	return 0;
}

static int read_line(br_sslio_context *io, char *buf, int max)
{
	int n = 0;
	while(n < max - 1)
	{
		if(br_sslio_read(io, buf + n, 1) != 1)
			return HTTPS_ERR_IO;
		if(buf[n] == '\n')
		{
			buf[n] = 0;
			return n;
		}
		n++;
	}
	return HTTPS_ERR_PROTOCOL;
}

/* Grows *data (holding len bytes, room for *cap + 1) to at least need bytes,
 * doubling, up to maxlen. On failure sets *err and returns false. */
static bool grow(u8 **data, u32 *cap, u32 len, u32 need, u32 maxlen, int *err)
{
	if(need > maxlen)
	{
		*err = HTTPS_ERR_TOO_BIG;
		return false;
	}
	u32 n = *cap;
	while(n < need)
		n = n * 2 > maxlen ? maxlen : n * 2;
	u8 *bigger = (u8 *)mem2_malloc(n + 1);
	if(!bigger)
	{
		*err = HTTPS_ERR_MEMORY;
		return false;
	}
	memcpy(bigger, *data, len);
	mem2_free(*data);
	*data = bigger;
	*cap = n;
	return true;
}

static int https_request_locked(const char *method, const char *host, const char *path,
              const char *contentType, const char *postData, bool errorBody,
              u8 **body, u32 *len, u32 maxlen, https_progress progress, void *arg)
{
	*body = NULL;
	*len = 0;
	lastTlsError = 0;
	lastIoError[0] = 0;

	s32 fd;
	int ret = connect_host(host, &fd);
	if(ret < 0)
		return ret;

	br_ssl_client_init_full(&sc, &xc, TAs, TAs_NUM);
	br_ssl_engine_set_versions(&sc.eng, BR_TLS12, BR_TLS12);
	/* certificates are checked against the console's clock */
	time_t now = time(NULL);
	br_x509_minimal_set_time(&xc, (uint32_t)(now / 86400) + 719528, (uint32_t)(now % 86400));
	br_ssl_engine_set_buffer(&sc.eng, iobuf, sizeof(iobuf), 1);
	inject_entropy();
	br_ssl_client_reset(&sc, host, 0);

	br_sslio_context io;
	br_sslio_init(&io, &sc.eng, sock_read, &fd, sock_write, &fd);

	char *headers = (char *)malloc(HEADER_MAX);
	if(!headers)
	{
		net_close(fd);
		return HTTPS_ERR_MEMORY;
	}
	u32 postLen = postData ? strlen(postData) : 0;
	int hlen = snprintf(headers, HEADER_MAX,
		"%s %s HTTP/1.1\r\n"
		"Host: %s\r\n"
		"User-Agent: %s\r\n"
		"Accept: */*\r\n",
		method, path, host, userAgent);
	if(postData)
		hlen += snprintf(headers + hlen, HEADER_MAX - hlen,
			"Content-Type: %s\r\n"
			"Content-Length: %u\r\n",
			contentType ? contentType : "application/x-www-form-urlencoded", (unsigned)postLen);
	snprintf(headers + hlen, HEADER_MAX - hlen, "Connection: close\r\n\r\n");

	u8 *data = NULL;
	u32 received = 0;
	int status;

	if(br_sslio_write_all(&io, headers, strlen(headers)) < 0 ||
	   (postLen && br_sslio_write_all(&io, postData, postLen) < 0) ||
	   br_sslio_flush(&io) < 0)
	{
		ret = HTTPS_ERR_TLS;
		goto done;
	}

	ret = read_headers(&io, headers, HEADER_MAX);
	if(ret < 0)
		goto done;
	if(sscanf(headers, "HTTP/1.%*d %d", &status) != 1)
	{
		ret = HTTPS_ERR_PROTOCOL;
		goto done;
	}
	ret = status;
	if(status != 200 && !errorBody)
		goto done;

	{
		const char *cl = find_header(headers, "Content-Length");
		const char *te = find_header(headers, "Transfer-Encoding");
		bool chunked = te && strncasecmp(te, "chunked", 7) == 0;
		u32 total = (!chunked && cl) ? strtoul(cl, NULL, 10) : 0;

		if(total > maxlen)
		{
			ret = HTTPS_ERR_TOO_BIG;
			goto done;
		}
		// unknown length: start small and grow (the menus may be using most
		// of MEM2, e.g. the Console layout's decoded covers)
		u32 cap = total ? total : (maxlen < 256 * 1024 ? maxlen : 256 * 1024);
		data = (u8 *)mem2_malloc(cap + 1);
		if(!data)
		{
			ret = HTTPS_ERR_MEMORY;
			goto done;
		}

		if(!chunked && total)
		{
			int r = read_exact(&io, data, total, &received, total, progress, arg);
			if(r < 0)
			{
				ret = r;
				goto done;
			}
		}
		else if(chunked)
		{
			char line[64];
			while(1)
			{
				if(read_line(&io, line, sizeof(line)) < 0)
				{
					ret = HTTPS_ERR_IO;
					goto done;
				}
				u32 size = strtoul(line, NULL, 16);
				if(size == 0)
					break;
				if(received + size > cap && !grow(&data, &cap, received, received + size, maxlen, &ret))
					goto done;
				int r = read_exact(&io, data + received, size, &received, 0, progress, arg);
				if(r < 0 || read_line(&io, line, sizeof(line)) < 0)
				{
					ret = r < 0 ? r : HTTPS_ERR_IO;
					goto done;
				}
			}
		}
		else
		{
			/* no length: read until the server closes */
			while(1)
			{
				if(received >= cap && !grow(&data, &cap, received, cap + 1, maxlen, &ret))
					goto done;
				int r = br_sslio_read(&io, data + received, cap - received);
				if(r <= 0)
					break;
				received += r;
				if(progress && progress(received, 0, arg))
				{
					ret = HTTPS_ERR_CANCELLED;
					goto done;
				}
			}
		}
		data[received] = 0;   /* text bodies can be used as strings */
		*body = data;
		*len = received;
		data = NULL;
	}

done:
	if(ret < 0 && ret != HTTPS_ERR_CANCELLED && ret != HTTPS_ERR_TOO_BIG)
	{
		int e = br_ssl_engine_last_error(&sc.eng);
		if(e)
		{
			lastTlsError = e;
			ret = HTTPS_ERR_TLS;
		}
	}
	if(data)
		mem2_free(data);
	free(headers);
	net_close(fd);
	return ret;
}

int https_request(const char *method, const char *host, const char *path,
              const char *contentType, const char *postData, bool errorBody,
              u8 **body, u32 *len, u32 maxlen, https_progress progress, void *arg)
{
	https_init();
	LWP_MutexLock(httpsLock);
	int r = https_request_locked(method, host, path, contentType, postData, errorBody,
		body, len, maxlen, progress, arg);
	LWP_MutexUnlock(httpsLock);
	return r;
}

int https_get(const char *host, const char *path, u8 **body, u32 *len, u32 maxlen,
              https_progress progress, void *arg)
{
	return https_request("GET", host, path, NULL, NULL, false, body, len, maxlen, progress, arg);
}

#endif
