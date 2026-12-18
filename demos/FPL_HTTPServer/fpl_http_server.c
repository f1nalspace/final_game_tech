/*
-------------------------------------------------------------------------------
Name:
	FPL-Demo | HTTP Server

Description:
	A Console Application serving the files of one folder over HTTP/1.1,
	built on the FPL network API.

	One thread serves any number of connections: every socket is non-blocking
	and fplNetworkPoll() waits for all of them at once. A connection reads its
	request, then streams the answer in pieces as far as the socket takes it,
	so a large file or a slow client never stalls the others.

	- GET and HEAD, everything else is 405
	- Keep-alive and pipelined requests, an idle timeout per connection
	- Request headers up to 8 KiB (431), request targets up to 2 KiB (414)
	- Directory listings, index.html as the page of a folder
	- Path protection: percent decoding, no "..", no drive or stream names, and
	  the final path is checked to lie below the root
	- /fpl-status: FPL version, platform, open connections, uptime
	- /fpl-status.json: the same as JSON, polled by the small JavaScript app in
	  www/app/ with XMLHttpRequest

	No HTTPS: TLS does not belong into FPL and is left out of this demo.

	By default the server binds to 127.0.0.1 only, it is reachable from other
	machines only with an explicit --bind.

Requirements:
	- C99 Compiler
	- Final Platform Layer

Author:
	Torsten Spaete

Changelog:
	## 2026-12-17
	- Initial creation of this demo

License:
	Copyright (c) 2017-2026 Torsten Spaete
	MIT License (See LICENSE file)
-------------------------------------------------------------------------------
*/

#define FPL_IMPLEMENTATION
#define FPL_NO_WINDOW
#define FPL_NO_VIDEO
#define FPL_NO_AUDIO
#include <final_platform_layer.h>

#include <stdarg.h> // va_list

// Endpoint the server binds to without --bind, the loopback address keeps it unreachable from the outside
#define HTTP_DEFAULT_BIND_TEXT "127.0.0.1:8080"
// Name of the folder served without --root
#define HTTP_DEFAULT_ROOT_FOLDER "www"
// Number of characters of the request line and all headers together, a longer request is answered with 431
#define HTTP_MAX_HEADER_SIZE 8192
// Number of characters of the request target, a longer one is answered with 414
#define HTTP_MAX_TARGET_LENGTH 2048
// Number of characters of the method and the version of a request line
#define HTTP_MAX_TOKEN_LENGTH 16
// Number of bytes sent in one go, files are streamed in pieces of this size
#define HTTP_SEND_BUFFER_SIZE 65536
// Number of characters of the access log line and of formatted pieces of a page
#define HTTP_LINE_CAPACITY 1024
// Number of entries a directory listing shows at most
#define HTTP_MAX_LISTING_ENTRIES 4096
// Status page path
#define HTTP_STATUS_PATH "/fpl-status"
// Status path for scripts, the same values as JSON
#define HTTP_STATUS_JSON_PATH "/fpl-status.json"
// Header of everything generated from the state of the server, a browser must ask again every time
#define HTTP_NO_STORE_HEADER "Cache-Control: no-store\r\n"

// Connections served at once without --max-connections
static const uint32_t httpDefaultMaxConnections = 256;
// Highest number --max-connections accepts
static const uint32_t httpMaxConnectionsLimit = 4096;
// Seconds a connection may be idle without --idle-timeout
static const uint32_t httpDefaultIdleTimeoutSeconds = 15;
// Highest number of seconds the time arguments accept
static const uint32_t httpMaxSeconds = 86400;
// Milliseconds a poll waits at most, so idle connections and the run time are looked at regularly
static const fplTimeoutValue httpWakeupInterval = 250;
// Backlog zero is the default backlog of the system
static const uint32_t httpDefaultBacklog = 0;
// Exit code for invalid arguments
static const int httpExitCodeArguments = 2;
// Exit code for a server that could not start
static const int httpExitCodeFailure = 1;
// Text length zero computes the length of a null-terminated text
static const size_t httpWholeTextLength = 0;

typedef enum HttpStatus {
	HttpStatus_Ok = 200,
	HttpStatus_MovedPermanently = 301,
	HttpStatus_BadRequest = 400,
	HttpStatus_NotFound = 404,
	HttpStatus_MethodNotAllowed = 405,
	HttpStatus_UriTooLong = 414,
	HttpStatus_HeaderFieldsTooLarge = 431,
	HttpStatus_InternalServerError = 500,
	HttpStatus_ServiceUnavailable = 503,
} HttpStatus;

typedef struct HttpOptions {
	fplNetworkEndpoint bindEndpoint;
	char rootPath[FPL_MAX_PATH_LENGTH];
	uint32_t maxConnections;
	uint32_t idleTimeoutSeconds;
	uint32_t runSeconds;
	bool dualStack;
	bool quiet;
} HttpOptions;

// A growing text in memory, for generated pages
typedef struct HttpText {
	char *data;
	size_t length;
	size_t capacity;
	bool isOutOfMemory;
} HttpText;

typedef struct HttpConnection {
	fplNetworkSocket networkSocket;
	char remoteText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
	// The request that is being received, pipelined requests stay behind it
	char request[HTTP_MAX_HEADER_SIZE + 1];
	size_t requestLength;
	// What is being sent: the bytes of the buffer, then the rest of a generated page or of a file
	uint8_t sendBuffer[HTTP_SEND_BUFFER_SIZE];
	size_t sendOffset;
	size_t sendSize;
	HttpText body;
	size_t bodyOffset;
	fplFileHandle file;
	uint64_t fileRemaining;
	bool hasFile;
	fplTimestamp lastActivity;
	bool isResponding;
	bool closeAfterResponse;
} HttpConnection;

typedef struct HttpServer {
	HttpOptions options;
	fplNetworkSocket listenSocket;
	HttpConnection **connections;
	fplNetworkPollEntry *pollEntries;
	fplTimestamp startTime;
	uint64_t requestCount;
	uint32_t openConnectionCount;
} HttpServer;

// The parsed request line and the headers the server looks at
typedef struct HttpRequest {
	char method[HTTP_MAX_TOKEN_LENGTH];
	char version[HTTP_MAX_TOKEN_LENGTH];
	char target[HTTP_MAX_TARGET_LENGTH + 1];
	bool hasHost;
	bool hasBody;
	bool wantsClose;
	bool wantsKeepAlive;
} HttpRequest;

//
// Text
//
static void HttpTextFree(HttpText *text) {
	if (text->data != fpl_null) {
		fplMemoryFree(text->data);
	}
	fplClearStruct(text);
}

static void HttpTextAppend(HttpText *text, const char *source, const size_t sourceLength) {
	const size_t minCapacity = 1024;
	if (text->isOutOfMemory) {
		return;
	}
	size_t requiredCapacity = text->length + sourceLength + 1;
	if (requiredCapacity > text->capacity) {
		size_t newCapacity = fplMax(text->capacity * 2, minCapacity);
		while (newCapacity < requiredCapacity) {
			newCapacity *= 2;
		}
		char *newData = (char *)fplMemoryAllocate(newCapacity);
		if (newData == fpl_null) {
			text->isOutOfMemory = true;
			return;
		}
		if (text->length > 0) {
			fplMemoryCopy(text->data, text->length, newData);
		}
		if (text->data != fpl_null) {
			fplMemoryFree(text->data);
		}
		text->data = newData;
		text->capacity = newCapacity;
	}
	if (sourceLength > 0) {
		fplMemoryCopy(source, sourceLength, text->data + text->length);
	}
	text->length += sourceLength;
	text->data[text->length] = 0;
}

static void HttpTextAppendString(HttpText *text, const char *source) {
	size_t sourceLength = fplGetStringLength(source);
	HttpTextAppend(text, source, sourceLength);
}

static void HttpTextAppendFormat(HttpText *text, const char *format, ...) {
	char line[HTTP_LINE_CAPACITY];
	va_list argList;
	va_start(argList, format);
	size_t lineLength = fplStringFormatArgs(line, sizeof(line), format, argList);
	va_end(argList);
	HttpTextAppend(text, line, lineLength);
}

// Appends text with the characters HTML gives a meaning escaped
static void HttpTextAppendHtml(HttpText *text, const char *source) {
	for (const char *p = source; *p != 0; ++p) {
		switch (*p) {
			case '<':
				HttpTextAppendString(text, "&lt;");
				break;
			case '>':
				HttpTextAppendString(text, "&gt;");
				break;
			case '&':
				HttpTextAppendString(text, "&amp;");
				break;
			case '"':
				HttpTextAppendString(text, "&quot;");
				break;
			case '\'':
				HttpTextAppendString(text, "&#39;");
				break;
			default:
				HttpTextAppend(text, p, 1);
				break;
		}
	}
}

// Appends text as the content of a JSON string, quotes, backslashes and control characters escaped
static void HttpTextAppendJson(HttpText *text, const char *source) {
	const char *hexDigits = "0123456789abcdef";
	const uint8_t firstPrintable = 0x20;
	for (const char *p = source; *p != 0; ++p) {
		uint8_t value = (uint8_t)*p;
		if (*p == '"' || *p == '\\') {
			char escaped[2];
			escaped[0] = '\\';
			escaped[1] = *p;
			HttpTextAppend(text, escaped, sizeof(escaped));
		} else if (value < firstPrintable) {
			char escaped[6];
			escaped[0] = '\\';
			escaped[1] = 'u';
			escaped[2] = '0';
			escaped[3] = '0';
			escaped[4] = hexDigits[value >> 4];
			escaped[5] = hexDigits[value & 0xF];
			HttpTextAppend(text, escaped, sizeof(escaped));
		} else {
			HttpTextAppend(text, p, 1);
		}
	}
}

// Appends a file name as part of a link, every byte outside the unreserved characters percent-encoded
static void HttpTextAppendUrlEncoded(HttpText *text, const char *source) {
	const char *hexDigits = "0123456789ABCDEF";
	for (const char *p = source; *p != 0; ++p) {
		char c = *p;
		bool isUnreserved = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~';
		if (isUnreserved) {
			HttpTextAppend(text, p, 1);
		} else {
			uint8_t value = (uint8_t)c;
			char encoded[3];
			encoded[0] = '%';
			encoded[1] = hexDigits[value >> 4];
			encoded[2] = hexDigits[value & 0xF];
			HttpTextAppend(text, encoded, sizeof(encoded));
		}
	}
}

//
// Small helpers
//

static char HttpToLower(const char c) {
	const char caseOffset = 'a' - 'A';
	char result = (c >= 'A' && c <= 'Z') ? (char)(c + caseOffset) : c;
	return(result);
}

static bool HttpIsEqualIgnoreCase(const char *a, const size_t aLength, const char *b) {
	size_t bLength = fplGetStringLength(b);
	if (aLength != bLength) {
		return(false);
	}
	for (size_t index = 0; index < aLength; ++index) {
		char lowerA = HttpToLower(a[index]);
		char lowerB = HttpToLower(b[index]);
		if (lowerA != lowerB) {
			return(false);
		}
	}
	return(true);
}

// Whether a comma separated header value contains a token, e.g. "keep-alive, Upgrade"
static bool HttpHeaderHasToken(const char *value, const size_t valueLength, const char *token) {
	size_t start = 0;
	while (start < valueLength) {
		size_t end = start;
		while (end < valueLength && value[end] != ',') {
			++end;
		}
		size_t tokenStart = start;
		size_t tokenEnd = end;
		while (tokenStart < tokenEnd && (value[tokenStart] == ' ' || value[tokenStart] == '\t')) {
			++tokenStart;
		}
		while (tokenEnd > tokenStart && (value[tokenEnd - 1] == ' ' || value[tokenEnd - 1] == '\t')) {
			--tokenEnd;
		}
		bool isToken = HttpIsEqualIgnoreCase(value + tokenStart, tokenEnd - tokenStart, token);
		if (isToken) {
			return(true);
		}
		start = end + 1;
	}
	return(false);
}

static int HttpHexValue(const char c) {
	const int letterOffset = 10;
	if (c >= '0' && c <= '9') {
		return(c - '0');
	}
	if (c >= 'a' && c <= 'f') {
		return(c - 'a' + letterOffset);
	}
	if (c >= 'A' && c <= 'F') {
		return(c - 'A' + letterOffset);
	}
	return(-1);
}

static const char *HttpGetStatusText(const HttpStatus status) {
	switch (status) {
		case HttpStatus_Ok:
			return("OK");
		case HttpStatus_MovedPermanently:
			return("Moved Permanently");
		case HttpStatus_BadRequest:
			return("Bad Request");
		case HttpStatus_NotFound:
			return("Not Found");
		case HttpStatus_MethodNotAllowed:
			return("Method Not Allowed");
		case HttpStatus_UriTooLong:
			return("URI Too Long");
		case HttpStatus_HeaderFieldsTooLarge:
			return("Request Header Fields Too Large");
		case HttpStatus_ServiceUnavailable:
			return("Service Unavailable");
		default:
			return("Internal Server Error");
	}
}

// The content type of a file by its extension
static const char *HttpGetContentType(const char *path) {
	typedef struct HttpContentType {
		const char *extension;
		const char *contentType;
	} HttpContentType;
	static const HttpContentType contentTypes[] = {
		{ "html", "text/html; charset=utf-8" },
		{ "htm", "text/html; charset=utf-8" },
		{ "css", "text/css; charset=utf-8" },
		{ "js", "text/javascript; charset=utf-8" },
		{ "mjs", "text/javascript; charset=utf-8" },
		{ "json", "application/json" },
		{ "txt", "text/plain; charset=utf-8" },
		{ "md", "text/plain; charset=utf-8" },
		{ "c", "text/plain; charset=utf-8" },
		{ "h", "text/plain; charset=utf-8" },
		{ "xml", "application/xml" },
		{ "svg", "image/svg+xml" },
		{ "png", "image/png" },
		{ "jpg", "image/jpeg" },
		{ "jpeg", "image/jpeg" },
		{ "gif", "image/gif" },
		{ "webp", "image/webp" },
		{ "ico", "image/x-icon" },
		{ "bmp", "image/bmp" },
		{ "wasm", "application/wasm" },
		{ "pdf", "application/pdf" },
		{ "zip", "application/zip" },
		{ "wav", "audio/wav" },
		{ "mp3", "audio/mpeg" },
		{ "ogg", "audio/ogg" },
		{ "mp4", "video/mp4" },
		{ "webm", "video/webm" },
	};
	const char *defaultType = "application/octet-stream";
	const char *extension = fpl_null;
	for (const char *p = path; *p != 0; ++p) {
		if (*p == '.') {
			extension = p + 1;
		} else if (*p == '/' || *p == '\\') {
			extension = fpl_null;
		}
	}
	if (extension == fpl_null) {
		return(defaultType);
	}
	size_t extensionLength = fplGetStringLength(extension);
	for (size_t typeIndex = 0; typeIndex < fplArrayCount(contentTypes); ++typeIndex) {
		bool isMatch = HttpIsEqualIgnoreCase(extension, extensionLength, contentTypes[typeIndex].extension);
		if (isMatch) {
			return(contentTypes[typeIndex].contentType);
		}
	}
	return(defaultType);
}

//
// Responses
//

// Writes the status line and the headers into the send buffer, the body follows from the text or the file of the connection
static void HttpBeginResponse(HttpServer *server, HttpConnection *connection, const HttpRequest *request, const HttpStatus status, const char *contentType, const uint64_t contentLength, const char *extraHeaders) {
	const char *statusText = HttpGetStatusText(status);
	const char *connectionValue = connection->closeAfterResponse ? "close" : "keep-alive";
	const char *extra = (extraHeaders != fpl_null) ? extraHeaders : "";
	size_t headerLength = fplStringFormat((char *)connection->sendBuffer, sizeof(connection->sendBuffer), "HTTP/1.1 %d %s\r\nServer: FPL_HTTPServer\r\nContent-Type: %s\r\nContent-Length: %llu\r\nConnection: %s\r\n%s\r\n", (int)status, statusText, contentType, (unsigned long long)contentLength, connectionValue, extra);
	connection->sendOffset = 0;
	connection->sendSize = headerLength;
	connection->bodyOffset = 0;
	connection->isResponding = true;
	++server->requestCount;
	if (!server->options.quiet) {
		const char *method = (request != fpl_null) ? request->method : "-";
		const char *target = (request != fpl_null) ? request->target : "-";
		const char *version = (request != fpl_null) ? request->version : "-";
		fplConsoleFormatOut("[%s] \"%s %s %s\" %d %llu\n", connection->remoteText, method, target, version, (int)status, (unsigned long long)contentLength);
	}
}

// Answers with a small HTML page that names the status
static void HttpSendErrorPage(HttpServer *server, HttpConnection *connection, const HttpRequest *request, const HttpStatus status, const char *extraHeaders) {
	const char *statusText = HttpGetStatusText(status);
	HttpTextFree(&connection->body);
	HttpTextAppendFormat(&connection->body, "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>%d %s</title></head>\n<body><h1>%d %s</h1><hr><p>FPL_HTTPServer</p></body></html>\n", (int)status, statusText, (int)status, statusText);
	bool isHead = (request != fpl_null) && fplIsStringEqual(request->method, "HEAD");
	uint64_t contentLength = connection->body.length;
	HttpBeginResponse(server, connection, request, status, "text/html; charset=utf-8", contentLength, extraHeaders);
	if (isHead) {
		HttpTextFree(&connection->body);
	}
}

// Sends a generated page that is in the text of the connection
static void HttpSendGeneratedPage(HttpServer *server, HttpConnection *connection, const HttpRequest *request, const char *contentType, const char *extraHeaders) {
	if (connection->body.isOutOfMemory) {
		HttpTextFree(&connection->body);
		connection->closeAfterResponse = true;
		HttpSendErrorPage(server, connection, request, HttpStatus_InternalServerError, fpl_null);
		return;
	}
	bool isHead = fplIsStringEqual(request->method, "HEAD");
	uint64_t contentLength = connection->body.length;
	HttpBeginResponse(server, connection, request, HttpStatus_Ok, contentType, contentLength, extraHeaders);
	if (isHead) {
		HttpTextFree(&connection->body);
	}
}

//
// Status page
//
static void HttpSendStatusPage(HttpServer *server, HttpConnection *connection, const HttpRequest *request) {
	fplPlatformType platformType = fplGetPlatformType();
	const char *platformName = fplGetPlatformName(platformType);
	fplTimestamp now = fplTimestampQuery();
	double uptimeSeconds = fplTimestampElapsed(server->startTime, now);
	HttpText *body = &connection->body;
	HttpTextFree(body);
	HttpTextAppendString(body, "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>FPL status</title><link rel=\"stylesheet\" href=\"/style.css\"></head>\n<body><h1>FPL status</h1>\n<table>\n");
	HttpTextAppendFormat(body, "<tr><th>FPL version</th><td>%s</td></tr>\n", FPL_VERSION_STRING);
	HttpTextAppendFormat(body, "<tr><th>Platform</th><td>%s</td></tr>\n", platformName);
	HttpTextAppendFormat(body, "<tr><th>Open connections</th><td>%u</td></tr>\n", (unsigned)server->openConnectionCount);
	HttpTextAppendFormat(body, "<tr><th>Requests served</th><td>%llu</td></tr>\n", (unsigned long long)server->requestCount);
	HttpTextAppendFormat(body, "<tr><th>Uptime</th><td>%.1f seconds</td></tr>\n", uptimeSeconds);
	HttpTextAppendString(body, "<tr><th>Root</th><td>");
	HttpTextAppendHtml(body, server->options.rootPath);
	HttpTextAppendString(body, "</td></tr>\n</table>\n<p><a href=\"/\">Back to the start page</a></p>\n</body></html>\n");
	HttpSendGeneratedPage(server, connection, request, "text/html; charset=utf-8", HTTP_NO_STORE_HEADER);
}

// The values of the status page as JSON, for scripts
static void HttpSendStatusJson(HttpServer *server, HttpConnection *connection, const HttpRequest *request) {
	fplPlatformType platformType = fplGetPlatformType();
	const char *platformName = fplGetPlatformName(platformType);
	fplTimestamp now = fplTimestampQuery();
	double uptimeSeconds = fplTimestampElapsed(server->startTime, now);
	HttpText *body = &connection->body;
	HttpTextFree(body);
	HttpTextAppendString(body, "{\"fplVersion\": \"");
	HttpTextAppendJson(body, FPL_VERSION_STRING);
	HttpTextAppendString(body, "\", \"platform\": \"");
	HttpTextAppendJson(body, platformName);
	HttpTextAppendFormat(body, "\", \"openConnections\": %u, \"requestsServed\": %llu, \"uptimeSeconds\": %.3f, \"root\": \"", (unsigned)server->openConnectionCount, (unsigned long long)server->requestCount, uptimeSeconds);
	HttpTextAppendJson(body, server->options.rootPath);
	HttpTextAppendString(body, "\"}\n");
	HttpSendGeneratedPage(server, connection, request, "application/json", HTTP_NO_STORE_HEADER);
}

//
// Files and folders
//

typedef struct HttpListingEntry {
	char name[FPL_MAX_FILENAME_LENGTH];
	uint64_t size;
	bool isDirectory;
} HttpListingEntry;

// Folders first, then by name
static bool HttpIsListingEntryBefore(const HttpListingEntry *a, const HttpListingEntry *b) {
	if (a->isDirectory != b->isDirectory) {
		return(a->isDirectory);
	}
	for (size_t index = 0;; ++index) {
		char lowerA = HttpToLower(a->name[index]);
		char lowerB = HttpToLower(b->name[index]);
		if (lowerA != lowerB || lowerA == 0) {
			return(lowerA < lowerB);
		}
	}
}

// Lists a folder as an HTML page, hidden entries and names starting with a dot are left out
static void HttpSendDirectoryListing(HttpServer *server, HttpConnection *connection, const HttpRequest *request, const char *directoryPath, const char *urlPath) {
	size_t entriesSize = sizeof(HttpListingEntry) * HTTP_MAX_LISTING_ENTRIES;
	HttpListingEntry *entries = (HttpListingEntry *)fplMemoryAllocate(entriesSize);
	if (entries == fpl_null) {
		connection->closeAfterResponse = true;
		HttpSendErrorPage(server, connection, request, HttpStatus_InternalServerError, fpl_null);
		return;
	}
	size_t entryCount = 0;
	fplFileEntry fileEntry;
	for (bool hasEntry = fplDirectoryListBegin(directoryPath, "*", &fileEntry); hasEntry; hasEntry = fplDirectoryListNext(&fileEntry)) {
		bool isHidden = (fileEntry.name[0] == '.') || ((fileEntry.attributes & fplFileAttributeFlags_Hidden) == fplFileAttributeFlags_Hidden);
		if (isHidden || entryCount >= HTTP_MAX_LISTING_ENTRIES) {
			continue;
		}
		HttpListingEntry *entry = &entries[entryCount];
		fplCopyString(fileEntry.name, entry->name, sizeof(entry->name));
		entry->size = (uint64_t)fileEntry.size;
		entry->isDirectory = (fileEntry.type == fplFileEntryType_Directory);
		// Insertion sort, a listing is short
		size_t insertIndex = entryCount;
		while (insertIndex > 0 && HttpIsListingEntryBefore(entry, &entries[insertIndex - 1])) {
			--insertIndex;
		}
		if (insertIndex < entryCount) {
			HttpListingEntry newEntry = *entry;
			for (size_t moveIndex = entryCount; moveIndex > insertIndex; --moveIndex) {
				entries[moveIndex] = entries[moveIndex - 1];
			}
			entries[insertIndex] = newEntry;
		}
		++entryCount;
	}
	fplDirectoryListEnd(&fileEntry);

	HttpText *body = &connection->body;
	HttpTextFree(body);
	HttpTextAppendString(body, "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>Index of ");
	HttpTextAppendHtml(body, urlPath);
	HttpTextAppendString(body, "</title><link rel=\"stylesheet\" href=\"/style.css\"></head>\n<body><h1>Index of ");
	HttpTextAppendHtml(body, urlPath);
	HttpTextAppendString(body, "</h1>\n<table>\n");
	bool isRoot = fplIsStringEqual(urlPath, "/");
	if (!isRoot) {
		HttpTextAppendString(body, "<tr><td><a href=\"../\">../</a></td><td></td></tr>\n");
	}
	for (size_t entryIndex = 0; entryIndex < entryCount; ++entryIndex) {
		const HttpListingEntry *entry = &entries[entryIndex];
		const char *suffix = entry->isDirectory ? "/" : "";
		HttpTextAppendString(body, "<tr><td><a href=\"");
		HttpTextAppendUrlEncoded(body, entry->name);
		HttpTextAppendString(body, suffix);
		HttpTextAppendString(body, "\">");
		HttpTextAppendHtml(body, entry->name);
		HttpTextAppendString(body, suffix);
		if (entry->isDirectory) {
			HttpTextAppendString(body, "</a></td><td></td></tr>\n");
		} else {
			HttpTextAppendFormat(body, "</a></td><td>%llu bytes</td></tr>\n", (unsigned long long)entry->size);
		}
	}
	HttpTextAppendFormat(body, "</table>\n<p>%zu entries, FPL_HTTPServer</p>\n</body></html>\n", entryCount);
	fplMemoryFree(entries);
	HttpSendGeneratedPage(server, connection, request, "text/html; charset=utf-8", fpl_null);
}

static void HttpSendFile(HttpServer *server, HttpConnection *connection, const HttpRequest *request, const char *filePath) {
	bool isOpen = fplFileOpenBinary(filePath, &connection->file);
	if (!isOpen) {
		HttpSendErrorPage(server, connection, request, HttpStatus_NotFound, fpl_null);
		return;
	}
	uint64_t fileSize = fplFileGetSizeFromHandle64(&connection->file);
	const char *contentType = HttpGetContentType(filePath);
	bool isHead = fplIsStringEqual(request->method, "HEAD");
	HttpBeginResponse(server, connection, request, HttpStatus_Ok, contentType, fileSize, fpl_null);
	if (isHead || fileSize == 0) {
		fplFileClose(&connection->file);
		return;
	}
	connection->hasFile = true;
	connection->fileRemaining = fileSize;
}

// Percent-decodes the path of a target and turns it into a file system path below the root, false with the status when it is not allowed
static bool HttpResolvePath(const HttpServer *server, const char *urlPath, char *outFilePath, const size_t maxFilePathLength, HttpStatus *outStatus) {
	char decoded[HTTP_MAX_TARGET_LENGTH + 1];
	size_t decodedLength = 0;
	for (const char *p = urlPath; *p != 0; ++p) {
		char c = *p;
		if (c == '%') {
			int highValue = HttpHexValue(p[1]);
			int lowValue = (highValue >= 0) ? HttpHexValue(p[2]) : -1;
			if (highValue < 0 || lowValue < 0) {
				*outStatus = HttpStatus_BadRequest;
				return(false);
			}
			const int bitsPerHexDigit = 4;
			c = (char)((highValue << bitsPerHexDigit) | lowValue);
			p += 2;
		}
		// A null byte would cut the path short, a backslash and a colon are path syntax on Windows (drives, streams)
		if (c == 0 || c == '\\' || c == ':') {
			*outStatus = HttpStatus_BadRequest;
			return(false);
		}
		decoded[decodedLength++] = c;
	}
	decoded[decodedLength] = 0;

	// Rebuild the path from its segments: empty ones are skipped, "." and ".." are refused
	size_t rootLength = fplCopyString(server->options.rootPath, outFilePath, maxFilePathLength);
	size_t pathLength = rootLength;
	size_t segmentStart = 0;
	while (segmentStart <= decodedLength) {
		size_t segmentEnd = segmentStart;
		while (segmentEnd < decodedLength && decoded[segmentEnd] != '/') {
			++segmentEnd;
		}
		size_t segmentLength = segmentEnd - segmentStart;
		const char *segment = decoded + segmentStart;
		segmentStart = segmentEnd + 1;
		if (segmentLength == 0) {
			continue;
		}
		bool isDotSegment = (segmentLength == 1 && segment[0] == '.') || (segmentLength == 2 && segment[0] == '.' && segment[1] == '.');
		if (isDotSegment) {
			*outStatus = HttpStatus_BadRequest;
			return(false);
		}
		// Hidden files stay hidden
		if (segment[0] == '.') {
			*outStatus = HttpStatus_NotFound;
			return(false);
		}
		if (pathLength + 1 + segmentLength + 1 > maxFilePathLength) {
			*outStatus = HttpStatus_NotFound;
			return(false);
		}
		outFilePath[pathLength++] = FPL_PATH_SEPARATOR;
		fplMemoryCopy(segment, segmentLength, outFilePath + pathLength);
		pathLength += segmentLength;
		outFilePath[pathLength] = 0;
	}

	// The final check: the path still starts with the root and goes on with a separator, whatever the segments were
	bool startsWithRoot = fplIsStringEqualLen(outFilePath, rootLength, server->options.rootPath, rootLength);
	bool continuesWithSeparator = (pathLength == rootLength) || (outFilePath[rootLength] == FPL_PATH_SEPARATOR);
	if (!startsWithRoot || !continuesWithSeparator) {
		*outStatus = HttpStatus_BadRequest;
		return(false);
	}
	return(true);
}

// Answers a request for a file or a folder
static void HttpServePath(HttpServer *server, HttpConnection *connection, const HttpRequest *request) {
	// The query and the fragment do not name a file
	char urlPath[HTTP_MAX_TARGET_LENGTH + 1];
	size_t urlPathLength = 0;
	while (request->target[urlPathLength] != 0 && request->target[urlPathLength] != '?' && request->target[urlPathLength] != '#') {
		urlPath[urlPathLength] = request->target[urlPathLength];
		++urlPathLength;
	}
	urlPath[urlPathLength] = 0;
	if (fplIsStringEqual(urlPath, HTTP_STATUS_PATH)) {
		HttpSendStatusPage(server, connection, request);
		return;
	}
	if (fplIsStringEqual(urlPath, HTTP_STATUS_JSON_PATH)) {
		HttpSendStatusJson(server, connection, request);
		return;
	}
	char filePath[FPL_MAX_PATH_LENGTH];
	HttpStatus refusedStatus = HttpStatus_BadRequest;
	bool isAllowed = HttpResolvePath(server, urlPath, filePath, sizeof(filePath), &refusedStatus);
	if (!isAllowed) {
		if (refusedStatus == HttpStatus_BadRequest) {
			connection->closeAfterResponse = true;
		}
		HttpSendErrorPage(server, connection, request, refusedStatus, fpl_null);
		return;
	}
	bool isDirectory = fplDirectoryExists(filePath);
	if (isDirectory) {
		// A folder without its slash would break the relative links of its page
		bool endsWithSlash = (urlPathLength > 0) && (urlPath[urlPathLength - 1] == '/');
		if (!endsWithSlash) {
			char locationHeader[HTTP_MAX_TARGET_LENGTH + HTTP_MAX_TOKEN_LENGTH];
			fplStringFormat(locationHeader, sizeof(locationHeader), "Location: %s/\r\n", urlPath);
			HttpSendErrorPage(server, connection, request, HttpStatus_MovedPermanently, locationHeader);
			return;
		}
		char indexPath[FPL_MAX_PATH_LENGTH];
		const size_t pathPartCount = 2;
		size_t indexPathLength = fplPathCombine(indexPath, sizeof(indexPath), pathPartCount, filePath, "index.html");
		bool hasIndex = (indexPathLength > 0) && fplFileExists(indexPath);
		if (hasIndex) {
			HttpSendFile(server, connection, request, indexPath);
		} else {
			HttpSendDirectoryListing(server, connection, request, filePath, urlPath);
		}
		return;
	}
	HttpSendFile(server, connection, request, filePath);
}

//
// Requests
//

// Finds the end of the headers, the empty line
static bool HttpFindHeaderEnd(const char *text, const size_t textLength, size_t *outHeaderLength) {
	const size_t terminatorLength = 4;
	for (size_t index = 0; index + terminatorLength <= textLength; ++index) {
		if (text[index] == '\r' && text[index + 1] == '\n' && text[index + 2] == '\r' && text[index + 3] == '\n') {
			*outHeaderLength = index + terminatorLength;
			return(true);
		}
	}
	return(false);
}

// Copies the next space separated token of the request line, false when it does not fit
static bool HttpTakeToken(const char *line, const size_t lineLength, size_t *position, char *outToken, const size_t maxTokenLength) {
	size_t start = *position;
	size_t end = start;
	while (end < lineLength && line[end] != ' ') {
		++end;
	}
	size_t tokenLength = end - start;
	if (tokenLength == 0 || tokenLength >= maxTokenLength) {
		return(false);
	}
	fplCopyStringLen(line + start, tokenLength, outToken, maxTokenLength);
	*position = (end < lineLength) ? end + 1 : end;
	return(true);
}

// Parses the request line and the headers, returns the status to answer with when the request is broken
static HttpStatus HttpParseRequest(const char *text, const size_t headerLength, HttpRequest *outRequest) {
	fplClearStruct(outRequest);
	size_t lineEnd = 0;
	while (lineEnd + 1 < headerLength && !(text[lineEnd] == '\r' && text[lineEnd + 1] == '\n')) {
		++lineEnd;
	}
	size_t position = 0;
	bool hasMethod = HttpTakeToken(text, lineEnd, &position, outRequest->method, sizeof(outRequest->method));
	size_t targetStart = position;
	while (position < lineEnd && text[position] != ' ') {
		++position;
	}
	size_t targetLength = position - targetStart;
	if (targetLength > HTTP_MAX_TARGET_LENGTH) {
		return(HttpStatus_UriTooLong);
	}
	if (targetLength > 0) {
		fplCopyStringLen(text + targetStart, targetLength, outRequest->target, sizeof(outRequest->target));
	}
	++position;
	bool hasVersion = HttpTakeToken(text, lineEnd, &position, outRequest->version, sizeof(outRequest->version));
	bool isHttp10 = fplIsStringEqual(outRequest->version, "HTTP/1.0");
	bool isHttp11 = fplIsStringEqual(outRequest->version, "HTTP/1.1");
	if (!hasMethod || targetLength == 0 || outRequest->target[0] != '/' || !hasVersion || position < lineEnd || (!isHttp10 && !isHttp11)) {
		return(HttpStatus_BadRequest);
	}

	// One header per line, "Name: value"
	size_t lineStart = lineEnd + 2;
	while (lineStart + 2 <= headerLength) {
		size_t end = lineStart;
		while (end + 1 < headerLength && !(text[end] == '\r' && text[end + 1] == '\n')) {
			++end;
		}
		if (end == lineStart) {
			break;
		}
		size_t colon = lineStart;
		while (colon < end && text[colon] != ':') {
			++colon;
		}
		if (colon == end || colon == lineStart) {
			return(HttpStatus_BadRequest);
		}
		const char *name = text + lineStart;
		size_t nameLength = colon - lineStart;
		size_t valueStart = colon + 1;
		while (valueStart < end && (text[valueStart] == ' ' || text[valueStart] == '\t')) {
			++valueStart;
		}
		const char *value = text + valueStart;
		size_t valueLength = end - valueStart;
		bool isHost = HttpIsEqualIgnoreCase(name, nameLength, "Host");
		bool isConnection = HttpIsEqualIgnoreCase(name, nameLength, "Connection");
		bool isContentLength = HttpIsEqualIgnoreCase(name, nameLength, "Content-Length");
		bool isTransferEncoding = HttpIsEqualIgnoreCase(name, nameLength, "Transfer-Encoding");
		if (isHost) {
			outRequest->hasHost = true;
		} else if (isConnection) {
			outRequest->wantsClose = HttpHeaderHasToken(value, valueLength, "close");
			outRequest->wantsKeepAlive = HttpHeaderHasToken(value, valueLength, "keep-alive");
		} else if (isTransferEncoding) {
			outRequest->hasBody = true;
		} else if (isContentLength) {
			bool isZero = (valueLength == 1 && value[0] == '0');
			if (!isZero) {
				outRequest->hasBody = true;
			}
		}
		lineStart = end + 2;
	}
	// HTTP/1.1 requires the host header, a GET or HEAD with a body is not supported here
	if ((isHttp11 && !outRequest->hasHost) || outRequest->hasBody) {
		return(HttpStatus_BadRequest);
	}
	return(HttpStatus_Ok);
}

// Answers the first complete request of the connection, when there is one
static void HttpProcessRequest(HttpServer *server, HttpConnection *connection) {
	size_t headerLength = 0;
	bool isComplete = HttpFindHeaderEnd(connection->request, connection->requestLength, &headerLength);
	if (!isComplete) {
		// A request line without its end after the longest allowed target is too long, whatever follows
		bool hasLineEnd = false;
		for (size_t index = 0; index + 1 < connection->requestLength; ++index) {
			if (connection->request[index] == '\r' && connection->request[index + 1] == '\n') {
				hasLineEnd = true;
				break;
			}
		}
		const size_t requestLineReserve = HTTP_MAX_TOKEN_LENGTH * 2;
		if (!hasLineEnd && connection->requestLength > HTTP_MAX_TARGET_LENGTH + requestLineReserve) {
			connection->closeAfterResponse = true;
			HttpSendErrorPage(server, connection, fpl_null, HttpStatus_UriTooLong, fpl_null);
		} else if (connection->requestLength >= HTTP_MAX_HEADER_SIZE) {
			connection->closeAfterResponse = true;
			HttpSendErrorPage(server, connection, fpl_null, HttpStatus_HeaderFieldsTooLarge, fpl_null);
		}
		return;
	}
	HttpRequest request;
	HttpStatus parseStatus = HttpParseRequest(connection->request, headerLength, &request);

	// Pipelined requests that follow stay in the buffer for after this answer
	size_t restLength = connection->requestLength - headerLength;
	for (size_t index = 0; index < restLength; ++index) {
		connection->request[index] = connection->request[headerLength + index];
	}
	connection->requestLength = restLength;
	connection->request[restLength] = 0;

	if (parseStatus != HttpStatus_Ok) {
		connection->closeAfterResponse = true;
		HttpSendErrorPage(server, connection, &request, parseStatus, fpl_null);
		return;
	}
	// HTTP/1.1 keeps the connection unless asked not to, HTTP/1.0 closes it unless asked not to
	bool isHttp10 = fplIsStringEqual(request.version, "HTTP/1.0");
	bool keepAlive = isHttp10 ? request.wantsKeepAlive : !request.wantsClose;
	connection->closeAfterResponse = !keepAlive;
	bool isGet = fplIsStringEqual(request.method, "GET");
	bool isHead = fplIsStringEqual(request.method, "HEAD");
	if (!isGet && !isHead) {
		HttpSendErrorPage(server, connection, &request, HttpStatus_MethodNotAllowed, "Allow: GET, HEAD\r\n");
		return;
	}
	HttpServePath(server, connection, &request);
}

//
// Connections
//

static void HttpCloseConnection(HttpServer *server, const uint32_t connectionIndex) {
	HttpConnection *connection = server->connections[connectionIndex];
	if (connection->hasFile) {
		fplFileClose(&connection->file);
	}
	HttpTextFree(&connection->body);
	fplNetworkSocketClose(&connection->networkSocket);
	fplMemoryFree(connection);
	server->connections[connectionIndex] = fpl_null;
	--server->openConnectionCount;
}

// Moves the unsent bytes to the front and fills the rest of the send buffer with the body, false when a file could not be read.
// The headers and the start of the body go out in one send, two small sends would wait for the delayed acknowledgement of the first.
static bool HttpFillSendBuffer(HttpConnection *connection) {
	size_t pendingSize = connection->sendSize - connection->sendOffset;
	for (size_t byteIndex = 0; byteIndex < pendingSize; ++byteIndex) {
		connection->sendBuffer[byteIndex] = connection->sendBuffer[connection->sendOffset + byteIndex];
	}
	connection->sendOffset = 0;
	connection->sendSize = pendingSize;
	size_t freeSize = sizeof(connection->sendBuffer) - connection->sendSize;
	uint8_t *target = connection->sendBuffer + connection->sendSize;
	if (freeSize > 0 && connection->body.data != fpl_null && connection->bodyOffset < connection->body.length) {
		size_t remainingSize = connection->body.length - connection->bodyOffset;
		size_t pieceSize = fplMin(remainingSize, freeSize);
		fplMemoryCopy(connection->body.data + connection->bodyOffset, pieceSize, target);
		connection->bodyOffset += pieceSize;
		connection->sendSize += pieceSize;
		return(true);
	}
	if (freeSize > 0 && connection->hasFile && connection->fileRemaining > 0) {
		uint64_t pieceSize = fplMin(connection->fileRemaining, (uint64_t)freeSize);
		uint64_t readSize = fplFileReadBlock64(&connection->file, pieceSize, target, freeSize);
		if (readSize == 0) {
			// The file got shorter while it was sent, the connection cannot be saved
			connection->fileRemaining = 0;
			connection->closeAfterResponse = true;
			return(false);
		}
		connection->fileRemaining -= readSize;
		connection->sendSize += (size_t)readSize;
	}
	return(true);
}

// Sends as much as the socket takes, false when the connection has to be closed
static bool HttpPumpResponse(HttpServer *server, HttpConnection *connection) {
	for (;;) {
		bool isFilled = HttpFillSendBuffer(connection);
		if (!isFilled || connection->sendOffset == connection->sendSize) {
			break;
		}
		size_t sentSize = 0;
		size_t remainingSize = connection->sendSize - connection->sendOffset;
		fplNetworkResult sendResult = fplNetworkSocketSend(&connection->networkSocket, connection->sendBuffer + connection->sendOffset, remainingSize, &sentSize);
		if (sendResult == fplNetworkResult_WouldBlock) {
			return(true);
		}
		if (sendResult != fplNetworkResult_Success) {
			return(false);
		}
		connection->sendOffset += sentSize;
		connection->lastActivity = fplTimestampQuery();
	}
	// The answer is complete
	if (connection->hasFile) {
		fplFileClose(&connection->file);
		connection->hasFile = false;
	}
	HttpTextFree(&connection->body);
	connection->sendOffset = 0;
	connection->sendSize = 0;
	connection->isResponding = false;
	if (connection->closeAfterResponse) {
		return(false);
	}
	// A pipelined request may be waiting already
	HttpProcessRequest(server, connection);
	if (connection->isResponding) {
		bool isFine = HttpPumpResponse(server, connection);
		return(isFine);
	}
	return(true);
}

// Receives what the client has sent, false when the connection has to be closed
static bool HttpReceiveRequest(HttpServer *server, HttpConnection *connection) {
	size_t freeSize = HTTP_MAX_HEADER_SIZE - connection->requestLength;
	size_t receivedSize = 0;
	fplNetworkResult receiveResult = fplNetworkSocketReceive(&connection->networkSocket, connection->request + connection->requestLength, freeSize, fplNetworkReceiveFlags_None, &receivedSize);
	if (receiveResult == fplNetworkResult_WouldBlock) {
		return(true);
	}
	if (receiveResult != fplNetworkResult_Success) {
		return(false);
	}
	connection->requestLength += receivedSize;
	connection->request[connection->requestLength] = 0;
	connection->lastActivity = fplTimestampQuery();
	HttpProcessRequest(server, connection);
	if (connection->isResponding) {
		bool isFine = HttpPumpResponse(server, connection);
		return(isFine);
	}
	return(true);
}

static void HttpAcceptConnection(HttpServer *server) {
	fplNetworkSocket acceptedSocket = fplZeroInit;
	fplNetworkEndpoint remoteEndpoint = fplZeroInit;
	fplNetworkResult acceptResult = fplNetworkSocketAccept(&server->listenSocket, fplNetworkSocketFlags_NonBlocking, &acceptedSocket, &remoteEndpoint);
	if (acceptResult != fplNetworkResult_Success) {
		return;
	}
	uint32_t freeIndex = server->options.maxConnections;
	for (uint32_t connectionIndex = 0; connectionIndex < server->options.maxConnections; ++connectionIndex) {
		if (server->connections[connectionIndex] == fpl_null) {
			freeIndex = connectionIndex;
			break;
		}
	}
	HttpConnection *connection = (freeIndex < server->options.maxConnections) ? (HttpConnection *)fplMemoryAllocate(sizeof(HttpConnection)) : fpl_null;
	if (connection == fpl_null) {
		// A full server says so in one blocking send of a short answer, then closes
		const char *busyAnswer = "HTTP/1.1 503 Service Unavailable\r\nServer: FPL_HTTPServer\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
		size_t busyLength = fplGetStringLength(busyAnswer);
		size_t sentSize = 0;
		fplNetworkSocketSend(&acceptedSocket, busyAnswer, busyLength, &sentSize);
		fplNetworkSocketClose(&acceptedSocket);
		return;
	}
	// Every answer is written in full anyway, so the last small piece of it should go out at once
	const int32_t noDelayEnabled = 1;
	fplNetworkSocketSetOption(&acceptedSocket, fplNetworkSocketOption_NoDelay, noDelayEnabled);
	connection->networkSocket = acceptedSocket;
	connection->lastActivity = fplTimestampQuery();
	fplNetworkFormatEndpoint(&remoteEndpoint, connection->remoteText, sizeof(connection->remoteText));
	server->connections[freeIndex] = connection;
	++server->openConnectionCount;
}

//
// Server loop
//
static void HttpRun(HttpServer *server) {
	const size_t firstConnectionEntry = 1;
	size_t entryCount = firstConnectionEntry + server->options.maxConnections;
	for (;;) {
		fplNetworkPollEntry *listenEntry = &server->pollEntries[0];
		listenEntry->networkSocket = &server->listenSocket;
		listenEntry->requestedFlags = fplNetworkPollFlags_Read;
		listenEntry->returnedFlags = fplNetworkPollFlags_None;
		for (uint32_t connectionIndex = 0; connectionIndex < server->options.maxConnections; ++connectionIndex) {
			HttpConnection *connection = server->connections[connectionIndex];
			fplNetworkPollEntry *entry = &server->pollEntries[firstConnectionEntry + connectionIndex];
			entry->returnedFlags = fplNetworkPollFlags_None;
			if (connection == fpl_null) {
				entry->networkSocket = fpl_null;
				continue;
			}
			entry->networkSocket = &connection->networkSocket;
			// A connection that answers waits until it can send, otherwise until the next request arrives
			entry->requestedFlags = connection->isResponding ? fplNetworkPollFlags_Write : fplNetworkPollFlags_Read;
		}
		size_t readyCount = 0;
		fplNetworkResult pollResult = fplNetworkPoll(server->pollEntries, entryCount, httpWakeupInterval, &readyCount);
		if (pollResult != fplNetworkResult_Success && pollResult != fplNetworkResult_Timeout) {
			const char *resultName = fplNetworkGetResultName(pollResult);
			fplConsoleFormatError("Poll failed: %s\n", resultName);
			break;
		}

		for (uint32_t connectionIndex = 0; connectionIndex < server->options.maxConnections; ++connectionIndex) {
			HttpConnection *connection = server->connections[connectionIndex];
			if (connection == fpl_null) {
				continue;
			}
			const fplNetworkPollEntry *entry = &server->pollEntries[firstConnectionEntry + connectionIndex];
			bool isOpen = true;
			if (entry->returnedFlags != fplNetworkPollFlags_None) {
				if (connection->isResponding) {
					isOpen = HttpPumpResponse(server, connection);
				} else {
					isOpen = HttpReceiveRequest(server, connection);
				}
			}
			// Taken after the work on the connection, fplTimestampElapsed needs the later timestamp as the finish
			fplTimestamp now = fplTimestampQuery();
			double idleSeconds = fplTimestampElapsed(connection->lastActivity, now);
			bool isIdle = isOpen && idleSeconds >= (double)server->options.idleTimeoutSeconds;
			if (!isOpen || isIdle) {
				HttpCloseConnection(server, connectionIndex);
			}
		}

		if ((listenEntry->returnedFlags & fplNetworkPollFlags_Read) == fplNetworkPollFlags_Read) {
			HttpAcceptConnection(server);
		}

		if (server->options.runSeconds > 0) {
			fplTimestamp now = fplTimestampQuery();
			double elapsedSeconds = fplTimestampElapsed(server->startTime, now);
			if (elapsedSeconds >= (double)server->options.runSeconds) {
				break;
			}
		}
	}
	for (uint32_t connectionIndex = 0; connectionIndex < server->options.maxConnections; ++connectionIndex) {
		if (server->connections[connectionIndex] != fpl_null) {
			HttpCloseConnection(server, connectionIndex);
		}
	}
}

//
// Startup
//

static void HttpPrintUsage(void) {
	fplConsoleOut("Usage: FPL_HTTPServer [options]\n");
	fplConsoleOut("  --root <folder>          Folder to serve, default the www folder next to the program\n");
	fplConsoleOut("  --bind <endpoint>        Numeric endpoint to bind, default " HTTP_DEFAULT_BIND_TEXT ", e.g. [::1]:8080 or 0.0.0.0:8080\n");
	fplConsoleOut("  --dual-stack             An IPv6 endpoint also serves IPv4 clients, e.g. with --bind [::]:8080\n");
	fplConsoleOut("  --max-connections <n>    Connections served at once, default 256, one more is answered with 503\n");
	fplConsoleOut("  --idle-timeout <s>       Seconds a connection may be idle, default 15\n");
	fplConsoleOut("  --run-seconds <s>        Stop after that many seconds, default: run until Ctrl+C\n");
	fplConsoleOut("  --quiet                  No access log\n");
	fplConsoleOut("  --help                   Print this help\n");
}

static bool HttpParseCount(const char *text, const uint32_t maxValue, uint32_t *outValue) {
	int32_t value = fplStringToS32(text);
	if (value <= 0 || (uint32_t)value > maxValue) {
		return(false);
	}
	*outValue = (uint32_t)value;
	return(true);
}

// The default root: the www folder next to the program, then the one in the working directory, then the folder of the program
static void HttpFindDefaultRoot(char *outRootPath, const size_t maxRootPathLength) {
	char executablePath[FPL_MAX_PATH_LENGTH];
	char executableDirectory[FPL_MAX_PATH_LENGTH];
	fplGetExecutableFilePath(executablePath, sizeof(executablePath));
	fplExtractFilePath(executablePath, executableDirectory, sizeof(executableDirectory));
	const size_t pathPartCount = 2;
	fplPathCombine(outRootPath, maxRootPathLength, pathPartCount, executableDirectory, HTTP_DEFAULT_ROOT_FOLDER);
	bool hasProgramFolder = fplDirectoryExists(outRootPath);
	if (hasProgramFolder) {
		return;
	}
	bool hasWorkingFolder = fplDirectoryExists(HTTP_DEFAULT_ROOT_FOLDER);
	if (hasWorkingFolder) {
		fplCopyString(HTTP_DEFAULT_ROOT_FOLDER, outRootPath, maxRootPathLength);
		return;
	}
	fplCopyString(executableDirectory, outRootPath, maxRootPathLength);
}

static bool HttpParseArguments(const int argc, char **argv, HttpOptions *outOptions, bool *outShowHelp) {
	const char *bindText = HTTP_DEFAULT_BIND_TEXT;
	const char *rootText = fpl_null;
	fplClearStruct(outOptions);
	outOptions->maxConnections = httpDefaultMaxConnections;
	outOptions->idleTimeoutSeconds = httpDefaultIdleTimeoutSeconds;
	*outShowHelp = false;
	for (int argIndex = 1; argIndex < argc; ++argIndex) {
		const char *arg = argv[argIndex];
		bool hasValue = (argIndex + 1) < argc;
		const char *value = hasValue ? argv[argIndex + 1] : fpl_null;
		bool isValid = true;
		if (fplIsStringEqual(arg, "--help")) {
			*outShowHelp = true;
			return(true);
		} else if (fplIsStringEqual(arg, "--dual-stack")) {
			outOptions->dualStack = true;
			continue;
		} else if (fplIsStringEqual(arg, "--quiet")) {
			outOptions->quiet = true;
			continue;
		} else if (!hasValue) {
			fplConsoleFormatError("Unknown argument or missing value: '%s'\n", arg);
			return(false);
		} else if (fplIsStringEqual(arg, "--root")) {
			rootText = value;
		} else if (fplIsStringEqual(arg, "--bind")) {
			bindText = value;
		} else if (fplIsStringEqual(arg, "--max-connections")) {
			isValid = HttpParseCount(value, httpMaxConnectionsLimit, &outOptions->maxConnections);
		} else if (fplIsStringEqual(arg, "--idle-timeout")) {
			isValid = HttpParseCount(value, httpMaxSeconds, &outOptions->idleTimeoutSeconds);
		} else if (fplIsStringEqual(arg, "--run-seconds")) {
			isValid = HttpParseCount(value, httpMaxSeconds, &outOptions->runSeconds);
		} else {
			fplConsoleFormatError("Unknown argument: '%s'\n", arg);
			return(false);
		}
		if (!isValid) {
			fplConsoleFormatError("Invalid value '%s' for %s\n", value, arg);
			return(false);
		}
		++argIndex;
	}
	bool parsedBind = fplNetworkParseEndpoint(bindText, httpWholeTextLength, &outOptions->bindEndpoint);
	if (!parsedBind) {
		fplConsoleFormatError("'%s' is no numeric endpoint, e.g. 127.0.0.1:8080 or [::1]:8080\n", bindText);
		return(false);
	}
	if (outOptions->dualStack && outOptions->bindEndpoint.family != fplNetworkAddressFamily_IPv6) {
		fplConsoleError("--dual-stack needs an IPv6 endpoint, e.g. --bind [::]:8080\n");
		return(false);
	}
	if (rootText != fpl_null) {
		fplCopyString(rootText, outOptions->rootPath, sizeof(outOptions->rootPath));
	} else {
		HttpFindDefaultRoot(outOptions->rootPath, sizeof(outOptions->rootPath));
	}
	// The root is compared against every resolved path, so it never ends with a separator
	size_t rootLength = fplGetStringLength(outOptions->rootPath);
	while (rootLength > 1 && (outOptions->rootPath[rootLength - 1] == '/' || outOptions->rootPath[rootLength - 1] == '\\')) {
		outOptions->rootPath[--rootLength] = 0;
	}
	bool hasRoot = fplDirectoryExists(outOptions->rootPath);
	if (!hasRoot) {
		fplConsoleFormatError("The root folder '%s' does not exist\n", outOptions->rootPath);
		return(false);
	}
	return(true);
}

static bool HttpOpenListenSocket(HttpServer *server) {
	const HttpOptions *options = &server->options;
	fplNetworkSocketFlags socketFlags = fplNetworkSocketFlags_NonBlocking | fplNetworkSocketFlags_ReuseAddress;
	if (options->dualStack) {
		socketFlags |= fplNetworkSocketFlags_DualStack;
	}
	fplNetworkResult result = fplNetworkSocketCreate(options->bindEndpoint.family, fplNetworkSocketType_Stream, socketFlags, &server->listenSocket);
	const char *failedStep = "Creating the socket";
	if (result == fplNetworkResult_Success) {
		result = fplNetworkSocketBind(&server->listenSocket, &options->bindEndpoint);
		failedStep = "Binding";
	}
	if (result == fplNetworkResult_Success) {
		result = fplNetworkSocketListen(&server->listenSocket, httpDefaultBacklog);
		failedStep = "Listening";
	}
	if (result != fplNetworkResult_Success) {
		const char *resultName = fplNetworkGetResultName(result);
		int32_t nativeError = fplNetworkGetLastNativeError();
		fplConsoleFormatError("%s failed: %s (native error %d)\n", failedStep, resultName, (int)nativeError);
		fplNetworkSocketClose(&server->listenSocket);
		return(false);
	}
	return(true);
}

int main(int argc, char **argv) {
	static HttpServer server;
	bool showHelp = false;
	bool parsed = HttpParseArguments(argc, argv, &server.options, &showHelp);
	if (!parsed || showHelp) {
		HttpPrintUsage();
		int exitCode = parsed ? 0 : httpExitCodeArguments;
		return(exitCode);
	}
	if (!fplPlatformInit(fplInitFlags_Console | fplInitFlags_Network, fpl_null)) {
		const char *lastError = fplGetLastError();
		fplConsoleFormatError("Platform initialization failed: %s\n", lastError);
		return(httpExitCodeFailure);
	}
	size_t connectionsSize = sizeof(HttpConnection *) * server.options.maxConnections;
	size_t pollEntryCount = server.options.maxConnections + 1;
	size_t pollEntriesSize = sizeof(fplNetworkPollEntry) * pollEntryCount;
	server.connections = (HttpConnection **)fplMemoryAllocate(connectionsSize);
	server.pollEntries = (fplNetworkPollEntry *)fplMemoryAllocate(pollEntriesSize);
	bool opened = (server.connections != fpl_null) && (server.pollEntries != fpl_null) && HttpOpenListenSocket(&server);
	int exitCode = httpExitCodeFailure;
	if (opened) {
		fplNetworkEndpoint boundEndpoint = fplZeroInit;
		fplNetworkSocketGetLocalEndpoint(&server.listenSocket, &boundEndpoint);
		char boundText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
		fplNetworkFormatEndpoint(&boundEndpoint, boundText, sizeof(boundText));
		fplConsoleFormatOut("Serving '%s' on http://%s/ with up to %u connections\n", server.options.rootPath, boundText, (unsigned)server.options.maxConnections);
		if (server.options.runSeconds > 0) {
			fplConsoleFormatOut("Stopping after %u seconds\n", (unsigned)server.options.runSeconds);
		} else {
			fplConsoleOut("Press Ctrl+C to stop\n");
		}
		server.startTime = fplTimestampQuery();
		HttpRun(&server);
		fplNetworkSocketClose(&server.listenSocket);
		fplConsoleFormatOut("Server stopped after %llu requests\n", (unsigned long long)server.requestCount);
		exitCode = 0;
	}
	// fplMemoryFree reports a null pointer as an argument error
	if (server.pollEntries != fpl_null) {
		fplMemoryFree(server.pollEntries);
	}
	if (server.connections != fpl_null) {
		fplMemoryFree(server.connections);
	}
	fplPlatformRelease();
	return(exitCode);
}
