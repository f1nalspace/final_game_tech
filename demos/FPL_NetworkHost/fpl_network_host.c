/*
-------------------------------------------------------------------------------
Name:
	FPL-Demo | Network Host

Description:
	A Console Application demonstrating a server on top of the FPL network API.

	It listens on TCP, UDP or a local socket and answers every client in one of
	four modes: echo, discard, print, or a small imitation of the QEMU machine
	protocol (QMP), which lets the client demo be tested without QEMU.

	Two ways of serving clients are shown: one thread that waits for every
	socket with fplNetworkPoll() and non-blocking sockets, or one thread per
	client with blocking sockets. FPL never creates a thread itself, the
	threads belong to this demo.

	Everything is chosen by arguments, see --help. By default the host binds to
	127.0.0.1 only, it is reachable from the outside only with an explicit
	--bind.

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

// Endpoint the host binds to without --bind, the loopback address keeps it unreachable from the outside
#define HOST_DEFAULT_BIND_TEXT "127.0.0.1:7777"
// Number of bytes received in one go from a stream
#define HOST_STREAM_BUFFER_SIZE 4096
// Number of bytes of the largest datagram, the UDP limit of IPv4 and IPv6
#define HOST_DATAGRAM_BUFFER_SIZE 65536
// Number of bytes a client may have queued for sending in the poll mode, a slower client is not read until it has caught up
#define HOST_OUTGOING_BUFFER_SIZE (HOST_STREAM_BUFFER_SIZE * 16)
// Number of characters of the largest QMP command the imitation accepts
#define HOST_QMP_OBJECT_MAX_LENGTH 8192
// Number of characters of the largest QMP reply or event the imitation sends
#define HOST_QMP_REPLY_MAX_LENGTH 1024
// Number of characters of the largest QMP command name
#define HOST_QMP_COMMAND_MAX_LENGTH 128

// Number of clients served at once without --max-clients
static const uint32_t hostDefaultMaxClients = 16;
// Highest number of clients --max-clients accepts
static const uint32_t hostMaxClientsLimit = 1024;
// Milliseconds a poll or a blocking receive waits at most, so the host can check the run time and send the QMP events
static const fplTimeoutValue hostWakeupInterval = 250;
// Seconds between two QMP events of a client
static const double hostQmpEventIntervalSeconds = 2.0;
// Backlog zero is the default backlog of the system
static const uint32_t hostDefaultBacklog = 0;
// Exit code for invalid arguments
static const int hostExitCodeArguments = 2;
// Exit code for a host that could not start
static const int hostExitCodeFailure = 1;

// Greeting of the QMP imitation, the same structure QEMU sends after a client has connected
static const char *hostQmpGreeting = "{\"QMP\": {\"version\": {\"qemu\": {\"micro\": 0, \"minor\": 1, \"major\": 1}, \"package\": \"FPL_NetworkHost\"}, \"capabilities\": []}}\r\n";

typedef enum HostTransport {
	HostTransport_Tcp = 0,
	HostTransport_Udp,
	HostTransport_Local,
} HostTransport;

typedef enum HostMode {
	// Sends every byte back
	HostMode_Echo = 0,
	// Reads and drops every byte
	HostMode_Discard,
	// Prints every byte as text
	HostMode_Print,
	// Imitates a QMP server
	HostMode_Qmp,
} HostMode;

typedef enum HostIo {
	// One thread waits for every socket with fplNetworkPoll()
	HostIo_Poll = 0,
	// One thread per client with blocking sockets
	HostIo_Threads,
} HostIo;

typedef struct HostOptions {
	fplNetworkEndpoint bindEndpoint;
	HostTransport transport;
	HostMode mode;
	HostIo io;
	uint32_t maxClients;
	uint32_t runSeconds;
	bool dualStack;
	bool reuseAddress;
	bool verbose;
} HostOptions;

typedef enum HostClientState {
	// The slot is unused
	HostClientState_Free = 0,
	// The client is connected and served
	HostClientState_Running,
	// The thread of the client has finished, the main thread cleans up the slot
	HostClientState_Finished,
} HostClientState;

struct HostServer;

typedef struct HostClient {
	fplNetworkSocket networkSocket;
	fplNetworkEndpoint remoteEndpoint;
	char remoteText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
	struct HostServer *server;
	fplThreadHandle *thread;
	// Bytes waiting to be sent in the poll mode
	uint8_t outgoing[HOST_OUTGOING_BUFFER_SIZE];
	size_t outgoingSize;
	size_t outgoingOffset;
	// The QMP command that is being received
	char qmpObject[HOST_QMP_OBJECT_MAX_LENGTH];
	size_t qmpObjectLength;
	int32_t qmpDepth;
	bool qmpInString;
	bool qmpEscaped;
	bool qmpNegotiated;
	fplTimestamp qmpLastEventTime;
	uint32_t qmpEventCount;
	uint32_t id;
	volatile int32_t state;
	// The client asked to be disconnected (QMP quit) or broke the protocol
	bool closeRequested;
} HostClient;

typedef struct HostServer {
	HostOptions options;
	fplNetworkSocket listenSocket;
	HostClient *clients;
	fplNetworkPollEntry *pollEntries;
	fplTimestamp startTime;
	uint32_t nextClientId;
	volatile int32_t stopRequested;
} HostServer;

//
// Arguments
//
static void HostPrintUsage(void) {
	fplConsoleOut("Usage: FPL_NetworkHost [options]\n");
	fplConsoleOut("  --tcp                 Listen for TCP connections (default)\n");
	fplConsoleOut("  --udp                 Receive UDP datagrams\n");
	fplConsoleOut("  --local <path>        Listen on a local socket file (AF_UNIX)\n");
	fplConsoleOut("  --bind <endpoint>     Numeric endpoint to bind, default " HOST_DEFAULT_BIND_TEXT ", e.g. [::1]:7777 or 0.0.0.0:7777\n");
	fplConsoleOut("  --dual-stack          An IPv6 endpoint also serves IPv4 peers, e.g. with --bind [::]:7777\n");
	fplConsoleOut("  --reuse-address       Bind again right after a restart, while old connections wait in TIME_WAIT\n");
	fplConsoleOut("  --mode <mode>         echo (default), discard, print or qmp (a QMP imitation for streams)\n");
	fplConsoleOut("  --io <io>             poll (default, one thread) or threads (one thread per client, streams only)\n");
	fplConsoleOut("  --max-clients <n>     Number of clients served at once, default 16\n");
	fplConsoleOut("  --run-seconds <n>     Stop after n seconds, default: run until Ctrl+C\n");
	fplConsoleOut("  --verbose             Print every receive and send\n");
	fplConsoleOut("  --help                Print this help\n");
}

static bool HostParseMode(const char *text, HostMode *outMode) {
	if (fplIsStringEqual(text, "echo")) {
		*outMode = HostMode_Echo;
	} else if (fplIsStringEqual(text, "discard")) {
		*outMode = HostMode_Discard;
	} else if (fplIsStringEqual(text, "print")) {
		*outMode = HostMode_Print;
	} else if (fplIsStringEqual(text, "qmp")) {
		*outMode = HostMode_Qmp;
	} else {
		return(false);
	}
	return(true);
}

static bool HostParseIo(const char *text, HostIo *outIo) {
	if (fplIsStringEqual(text, "poll")) {
		*outIo = HostIo_Poll;
	} else if (fplIsStringEqual(text, "threads")) {
		*outIo = HostIo_Threads;
	} else {
		return(false);
	}
	return(true);
}

// Parses a positive number, false for text that is not a number from 1 to the maximum
static bool HostParseCount(const char *text, const uint32_t maxValue, uint32_t *outValue) {
	int32_t value = fplStringToS32(text);
	if (value <= 0 || (uint32_t)value > maxValue) {
		return(false);
	}
	*outValue = (uint32_t)value;
	return(true);
}

// Returns false and prints the reason when an argument is invalid
static bool HostParseArguments(const int argc, char **argv, HostOptions *outOptions, bool *outShowHelp) {
	const uint32_t maxRunSeconds = INT32_MAX;
	const char *bindText = HOST_DEFAULT_BIND_TEXT;
	const char *localPath = fpl_null;
	bool hasBind = false;
	fplClearStruct(outOptions);
	outOptions->transport = HostTransport_Tcp;
	outOptions->mode = HostMode_Echo;
	outOptions->io = HostIo_Poll;
	outOptions->maxClients = hostDefaultMaxClients;
	*outShowHelp = false;
	for (int argIndex = 1; argIndex < argc; ++argIndex) {
		const char *arg = argv[argIndex];
		bool hasValue = (argIndex + 1) < argc;
		const char *value = hasValue ? argv[argIndex + 1] : fpl_null;
		if (fplIsStringEqual(arg, "--help")) {
			*outShowHelp = true;
			return(true);
		} else if (fplIsStringEqual(arg, "--tcp")) {
			outOptions->transport = HostTransport_Tcp;
		} else if (fplIsStringEqual(arg, "--udp")) {
			outOptions->transport = HostTransport_Udp;
		} else if (fplIsStringEqual(arg, "--local") && hasValue) {
			outOptions->transport = HostTransport_Local;
			localPath = value;
			++argIndex;
		} else if (fplIsStringEqual(arg, "--bind") && hasValue) {
			bindText = value;
			hasBind = true;
			++argIndex;
		} else if (fplIsStringEqual(arg, "--dual-stack")) {
			outOptions->dualStack = true;
		} else if (fplIsStringEqual(arg, "--reuse-address")) {
			outOptions->reuseAddress = true;
		} else if (fplIsStringEqual(arg, "--mode") && hasValue) {
			bool isMode = HostParseMode(value, &outOptions->mode);
			if (!isMode) {
				fplConsoleFormatError("Unknown mode '%s'\n", value);
				return(false);
			}
			++argIndex;
		} else if (fplIsStringEqual(arg, "--io") && hasValue) {
			bool isIo = HostParseIo(value, &outOptions->io);
			if (!isIo) {
				fplConsoleFormatError("Unknown io '%s'\n", value);
				return(false);
			}
			++argIndex;
		} else if (fplIsStringEqual(arg, "--max-clients") && hasValue) {
			bool isCount = HostParseCount(value, hostMaxClientsLimit, &outOptions->maxClients);
			if (!isCount) {
				fplConsoleFormatError("--max-clients needs a number from 1 to %u\n", (unsigned)hostMaxClientsLimit);
				return(false);
			}
			++argIndex;
		} else if (fplIsStringEqual(arg, "--run-seconds") && hasValue) {
			bool isCount = HostParseCount(value, maxRunSeconds, &outOptions->runSeconds);
			if (!isCount) {
				fplConsoleFormatError("--run-seconds needs a positive number\n");
				return(false);
			}
			++argIndex;
		} else if (fplIsStringEqual(arg, "--verbose")) {
			outOptions->verbose = true;
		} else {
			fplConsoleFormatError("Unknown argument or missing value: '%s'\n", arg);
			return(false);
		}
	}

	if (outOptions->transport == HostTransport_Local) {
		if (hasBind) {
			fplConsoleFormatError("--bind and --local exclude each other\n");
			return(false);
		}
		bool madeLocal = fplNetworkMakeEndpointLocal(localPath, &outOptions->bindEndpoint);
		if (!madeLocal) {
			fplConsoleFormatError("The local socket path '%s' is empty or too long\n", localPath);
			return(false);
		}
	} else {
		bool parsedBind = fplNetworkParseEndpoint(bindText, 0, &outOptions->bindEndpoint);
		if (!parsedBind) {
			fplConsoleFormatError("'%s' is no numeric endpoint, e.g. 127.0.0.1:7777 or [::1]:7777\n", bindText);
			return(false);
		}
	}
	if (outOptions->dualStack && outOptions->bindEndpoint.family != fplNetworkAddressFamily_IPv6) {
		fplConsoleFormatError("--dual-stack needs an IPv6 endpoint, e.g. --bind [::]:7777\n");
		return(false);
	}
	if (outOptions->transport == HostTransport_Udp) {
		if (outOptions->mode == HostMode_Qmp) {
			fplConsoleFormatError("QMP needs a stream, use --tcp or --local\n");
			return(false);
		}
		if (outOptions->io == HostIo_Threads) {
			fplConsoleFormatError("UDP has a single socket, --io threads needs --tcp or --local\n");
			return(false);
		}
	}
	return(true);
}

static const char *HostGetModeName(const HostMode mode) {
	switch (mode) {
		case HostMode_Echo:
			return("echo");
		case HostMode_Discard:
			return("discard");
		case HostMode_Print:
			return("print");
		case HostMode_Qmp:
			return("qmp");
		default:
			return("unknown");
	}
}

static const char *HostGetTransportName(const HostTransport transport) {
	switch (transport) {
		case HostTransport_Tcp:
			return("TCP");
		case HostTransport_Udp:
			return("UDP");
		case HostTransport_Local:
			return("local socket");
		default:
			return("unknown");
	}
}

static bool HostIsStopRequested(HostServer *server) {
	int32_t stopRequested = fplAtomicLoadS32(&server->stopRequested);
	return(stopRequested != 0);
}

//
// Printing
//

// Prints received bytes as text, every byte that is not printable as \xNN, so binary data cannot garble the console
static void HostPrintData(const char *source, const uint8_t *data, const size_t dataSize) {
	const char *hexDigits = "0123456789abcdef";
	const uint8_t firstPrintable = 0x20;
	const uint8_t lastPrintable = 0x7E;
	const size_t escapedCharCount = 4;
	char line[HOST_STREAM_BUFFER_SIZE * 4 + 1];
	size_t lineLength = 0;
	for (size_t byteIndex = 0; byteIndex < dataSize && lineLength + escapedCharCount < sizeof(line); ++byteIndex) {
		uint8_t value = data[byteIndex];
		if (value == '\n') {
			line[lineLength++] = '\\';
			line[lineLength++] = 'n';
		} else if (value == '\r') {
			line[lineLength++] = '\\';
			line[lineLength++] = 'r';
		} else if (value >= firstPrintable && value <= lastPrintable && value != '\\') {
			line[lineLength++] = (char)value;
		} else {
			line[lineLength++] = '\\';
			line[lineLength++] = 'x';
			line[lineLength++] = hexDigits[value >> 4];
			line[lineLength++] = hexDigits[value & 0xF];
		}
	}
	line[lineLength] = 0;
	fplConsoleFormatOut("[%s] %zu bytes: %s\n", source, dataSize, line);
}

static void HostPrintResult(const char *what, const fplNetworkResult result) {
	const char *resultName = fplNetworkGetResultName(result);
	int32_t nativeError = fplNetworkGetLastNativeError();
	fplConsoleFormatError("%s failed: %s (native error %d)\n", what, resultName, (int)nativeError);
}

//
// Sending
//

// Sends everything on a blocking socket, the threads mode uses it
static bool HostSendAll(const fplNetworkSocket *networkSocket, const void *data, const size_t dataSize) {
	const uint8_t *bytes = (const uint8_t *)data;
	size_t offset = 0;
	while (offset < dataSize) {
		size_t sentSize = 0;
		size_t remainingSize = dataSize - offset;
		fplNetworkResult sendResult = fplNetworkSocketSend(networkSocket, bytes + offset, remainingSize, &sentSize);
		if (sendResult != fplNetworkResult_Success) {
			return(false);
		}
		offset += sentSize;
	}
	return(true);
}

// Moves the unsent bytes to the front of the outgoing buffer
static void HostCompactOutgoing(HostClient *client) {
	if (client->outgoingOffset == 0) {
		return;
	}
	size_t remainingSize = client->outgoingSize - client->outgoingOffset;
	// Copy forward byte by byte, source and target overlap
	for (size_t byteIndex = 0; byteIndex < remainingSize; ++byteIndex) {
		client->outgoing[byteIndex] = client->outgoing[client->outgoingOffset + byteIndex];
	}
	client->outgoingSize = remainingSize;
	client->outgoingOffset = 0;
}

// Sends data to a client: blocking in the threads mode, queued in the poll mode; false when the client cannot take it
static bool HostClientWrite(HostClient *client, const void *data, const size_t dataSize) {
	HostServer *server = client->server;
	if (server->options.verbose) {
		fplConsoleFormatOut("[%s] sending %zu bytes\n", client->remoteText, dataSize);
	}
	if (server->options.io == HostIo_Threads) {
		bool sent = HostSendAll(&client->networkSocket, data, dataSize);
		return(sent);
	}
	HostCompactOutgoing(client);
	size_t freeSize = sizeof(client->outgoing) - client->outgoingSize;
	if (dataSize > freeSize) {
		return(false);
	}
	fplMemoryCopy(data, dataSize, client->outgoing + client->outgoingSize);
	client->outgoingSize += dataSize;
	return(true);
}

// Sends as much of the queued data as the non-blocking socket takes
static fplNetworkResult HostClientFlush(HostClient *client) {
	while (client->outgoingOffset < client->outgoingSize) {
		size_t sentSize = 0;
		size_t remainingSize = client->outgoingSize - client->outgoingOffset;
		fplNetworkResult sendResult = fplNetworkSocketSend(&client->networkSocket, client->outgoing + client->outgoingOffset, remainingSize, &sentSize);
		if (sendResult == fplNetworkResult_WouldBlock) {
			return(fplNetworkResult_Success);
		}
		if (sendResult != fplNetworkResult_Success) {
			return(sendResult);
		}
		client->outgoingOffset += sentSize;
	}
	client->outgoingOffset = 0;
	client->outgoingSize = 0;
	return(fplNetworkResult_Success);
}

//
// QMP imitation
//

// Skips the characters of a JSON string that starts at the quote, returns the index behind the closing quote
static size_t HostJsonSkipString(const char *text, const size_t textLength, size_t index) {
	++index;
	while (index < textLength) {
		char c = text[index];
		if (c == '\\') {
			index += 2;
			continue;
		}
		++index;
		if (c == '"') {
			break;
		}
	}
	return(index);
}

static size_t HostJsonSkipWhitespace(const char *text, const size_t textLength, size_t index) {
	while (index < textLength && (text[index] == ' ' || text[index] == '\t' || text[index] == '\r' || text[index] == '\n')) {
		++index;
	}
	return(index);
}

// Skips one JSON value of any kind, returns the index behind it
static size_t HostJsonSkipValue(const char *text, const size_t textLength, size_t index) {
	if (index >= textLength) {
		return(index);
	}
	char first = text[index];
	if (first == '"') {
		size_t result = HostJsonSkipString(text, textLength, index);
		return(result);
	}
	if (first == '{' || first == '[') {
		int32_t depth = 0;
		while (index < textLength) {
			char c = text[index];
			if (c == '"') {
				index = HostJsonSkipString(text, textLength, index);
				continue;
			}
			if (c == '{' || c == '[') {
				++depth;
			} else if (c == '}' || c == ']') {
				--depth;
			}
			++index;
			if (depth == 0) {
				break;
			}
		}
		return(index);
	}
	while (index < textLength && text[index] != ',' && text[index] != '}' && text[index] != ']' && text[index] != ' ' && text[index] != '\r' && text[index] != '\n' && text[index] != '\t') {
		++index;
	}
	return(index);
}

// Finds the raw text of a value of the outermost JSON object by its key, strings keep their quotes
static bool HostJsonFindValue(const char *objectText, const size_t objectLength, const char *key, size_t *outValueStart, size_t *outValueLength) {
	size_t keyLength = fplGetStringLength(key);
	size_t index = HostJsonSkipWhitespace(objectText, objectLength, 0);
	if (index >= objectLength || objectText[index] != '{') {
		return(false);
	}
	++index;
	while (index < objectLength) {
		index = HostJsonSkipWhitespace(objectText, objectLength, index);
		if (index >= objectLength || objectText[index] != '"') {
			return(false);
		}
		size_t keyStart = index + 1;
		index = HostJsonSkipString(objectText, objectLength, index);
		size_t foundKeyLength = index - keyStart - 1;
		index = HostJsonSkipWhitespace(objectText, objectLength, index);
		if (index >= objectLength || objectText[index] != ':') {
			return(false);
		}
		++index;
		index = HostJsonSkipWhitespace(objectText, objectLength, index);
		size_t valueStart = index;
		index = HostJsonSkipValue(objectText, objectLength, index);
		bool isKeyLengthEqual = (foundKeyLength == keyLength);
		if (isKeyLengthEqual) {
			bool isKeyEqual = fplIsStringEqualLen(objectText + keyStart, foundKeyLength, key, keyLength);
			if (isKeyEqual) {
				*outValueStart = valueStart;
				*outValueLength = index - valueStart;
				return(true);
			}
		}
		index = HostJsonSkipWhitespace(objectText, objectLength, index);
		if (index < objectLength && objectText[index] == ',') {
			++index;
		} else {
			return(false);
		}
	}
	return(false);
}

// Seconds and microseconds since the host has started, QEMU sends the wall clock instead
static void HostQmpGetTimestamp(HostServer *server, uint64_t *outSeconds, uint32_t *outMicroseconds) {
	const double microsecondsPerSecond = 1000000.0;
	fplTimestamp now = fplTimestampQuery();
	double elapsedSeconds = fplTimestampElapsed(server->startTime, now);
	uint64_t wholeSeconds = (uint64_t)elapsedSeconds;
	double fraction = elapsedSeconds - (double)wholeSeconds;
	*outSeconds = wholeSeconds;
	*outMicroseconds = (uint32_t)(fraction * microsecondsPerSecond);
}

static bool HostQmpSendEvent(HostClient *client, const char *eventName, const char *eventData) {
	uint64_t seconds = 0;
	uint32_t microseconds = 0;
	HostQmpGetTimestamp(client->server, &seconds, &microseconds);
	char eventText[HOST_QMP_REPLY_MAX_LENGTH];
	size_t eventLength = fplStringFormat(eventText, sizeof(eventText), "{\"timestamp\": {\"seconds\": %llu, \"microseconds\": %u}, \"event\": \"%s\", \"data\": %s}\r\n", (unsigned long long)seconds, (unsigned)microseconds, eventName, eventData);
	bool written = HostClientWrite(client, eventText, eventLength);
	return(written);
}

// Sends a reply, with the id of the command when it had one, as QEMU does
static bool HostQmpSendReply(HostClient *client, const char *replyBody, const char *idText, const size_t idLength) {
	char replyText[HOST_QMP_REPLY_MAX_LENGTH];
	size_t replyLength;
	if (idText != fpl_null) {
		replyLength = fplStringFormat(replyText, sizeof(replyText), "{%s, \"id\": %.*s}\r\n", replyBody, (int)idLength, idText);
	} else {
		replyLength = fplStringFormat(replyText, sizeof(replyText), "{%s}\r\n", replyBody);
	}
	if (replyLength == 0) {
		return(false);
	}
	if (client->server->options.verbose) {
		fplConsoleFormatOut("[%s] QMP reply: {%s}\n", client->remoteText, replyBody);
	}
	bool written = HostClientWrite(client, replyText, replyLength);
	return(written);
}

// Answers one complete QMP command
static bool HostQmpHandleCommand(HostClient *client, const char *objectText, const size_t objectLength) {
	const char *idText = fpl_null;
	size_t idStart = 0;
	size_t idLength = 0;
	bool hasId = HostJsonFindValue(objectText, objectLength, "id", &idStart, &idLength);
	if (hasId) {
		idText = objectText + idStart;
	}

	size_t executeStart = 0;
	size_t executeLength = 0;
	bool hasExecute = HostJsonFindValue(objectText, objectLength, "execute", &executeStart, &executeLength);
	const size_t quoteCount = 2;
	if (!hasExecute || executeLength < quoteCount || objectText[executeStart] != '"') {
		bool sent = HostQmpSendReply(client, "\"error\": {\"class\": \"GenericError\", \"desc\": \"QMP input lacks member 'execute'\"}", idText, idLength);
		return(sent);
	}
	char command[HOST_QMP_COMMAND_MAX_LENGTH];
	size_t commandLength = executeLength - quoteCount;
	if (commandLength >= sizeof(command)) {
		commandLength = sizeof(command) - 1;
	}
	fplCopyStringLen(objectText + executeStart + 1, commandLength, command, sizeof(command));
	fplConsoleFormatOut("[%s] QMP command '%s'\n", client->remoteText, command);

	if (fplIsStringEqual(command, "qmp_capabilities")) {
		if (client->qmpNegotiated) {
			bool sent = HostQmpSendReply(client, "\"error\": {\"class\": \"CommandNotFound\", \"desc\": \"Capabilities negotiation is already complete, command ignored\"}", idText, idLength);
			return(sent);
		}
		// The first event follows one interval after the negotiation
		client->qmpNegotiated = true;
		client->qmpLastEventTime = fplTimestampQuery();
		bool sent = HostQmpSendReply(client, "\"return\": {}", idText, idLength);
		return(sent);
	}
	if (!client->qmpNegotiated) {
		bool sent = HostQmpSendReply(client, "\"error\": {\"class\": \"CommandNotFound\", \"desc\": \"Expecting capabilities negotiation with 'qmp_capabilities'\"}", idText, idLength);
		return(sent);
	}
	if (fplIsStringEqual(command, "query-status")) {
		bool sent = HostQmpSendReply(client, "\"return\": {\"status\": \"running\", \"running\": true}", idText, idLength);
		return(sent);
	}
	if (fplIsStringEqual(command, "query-version")) {
		bool sent = HostQmpSendReply(client, "\"return\": {\"qemu\": {\"micro\": 0, \"minor\": 1, \"major\": 1}, \"package\": \"FPL_NetworkHost\"}", idText, idLength);
		return(sent);
	}
	if (fplIsStringEqual(command, "quit")) {
		// QEMU sends the shutdown event before the reply, the imitation keeps running and only disconnects this client
		bool sentEvent = HostQmpSendEvent(client, "SHUTDOWN", "{\"guest\": false, \"reason\": \"host-qmp-quit\"}");
		bool sentReply = HostQmpSendReply(client, "\"return\": {}", idText, idLength);
		client->closeRequested = true;
		return(sentEvent && sentReply);
	}
	char errorBody[HOST_QMP_REPLY_MAX_LENGTH];
	fplStringFormat(errorBody, sizeof(errorBody), "\"error\": {\"class\": \"CommandNotFound\", \"desc\": \"The command %s has not been found\"}", command);
	bool sent = HostQmpSendReply(client, errorBody, idText, idLength);
	return(sent);
}

// Splits the received bytes into JSON objects, QMP has no other framing; false when the client broke the protocol
static bool HostQmpReceive(HostClient *client, const uint8_t *data, const size_t dataSize) {
	for (size_t byteIndex = 0; byteIndex < dataSize; ++byteIndex) {
		char c = (char)data[byteIndex];
		if (client->qmpDepth == 0 && c != '{') {
			// Whitespace and line endings between two commands
			continue;
		}
		if (client->qmpObjectLength + 1 >= sizeof(client->qmpObject)) {
			fplConsoleFormatError("[%s] QMP command is longer than %d characters, disconnecting\n", client->remoteText, (int)HOST_QMP_OBJECT_MAX_LENGTH);
			return(false);
		}
		client->qmpObject[client->qmpObjectLength++] = c;
		if (client->qmpInString) {
			if (client->qmpEscaped) {
				client->qmpEscaped = false;
			} else if (c == '\\') {
				client->qmpEscaped = true;
			} else if (c == '"') {
				client->qmpInString = false;
			}
			continue;
		}
		if (c == '"') {
			client->qmpInString = true;
		} else if (c == '{' || c == '[') {
			++client->qmpDepth;
		} else if (c == '}' || c == ']') {
			--client->qmpDepth;
			if (client->qmpDepth == 0) {
				client->qmpObject[client->qmpObjectLength] = 0;
				bool handled = HostQmpHandleCommand(client, client->qmpObject, client->qmpObjectLength);
				client->qmpObjectLength = 0;
				if (!handled) {
					return(false);
				}
			}
		}
	}
	return(true);
}

// Sends the next event when it is due, true while the client is fine
static bool HostQmpUpdateEvents(HostClient *client) {
	if (!client->qmpNegotiated || client->closeRequested) {
		return(true);
	}
	fplTimestamp now = fplTimestampQuery();
	double secondsSinceEvent = fplTimestampElapsed(client->qmpLastEventTime, now);
	if (secondsSinceEvent < hostQmpEventIntervalSeconds) {
		return(true);
	}
	client->qmpLastEventTime = now;
	++client->qmpEventCount;
	char eventData[HOST_QMP_COMMAND_MAX_LENGTH];
	fplStringFormat(eventData, sizeof(eventData), "{\"count\": %u}", (unsigned)client->qmpEventCount);
	bool sent = HostQmpSendEvent(client, "FPL_HEARTBEAT", eventData);
	return(sent);
}

//
// Clients
//

// Everything a client has sent goes through the mode, false when the client must be disconnected
static bool HostClientHandleData(HostClient *client, const uint8_t *data, const size_t dataSize) {
	HostServer *server = client->server;
	if (server->options.verbose) {
		fplConsoleFormatOut("[%s] received %zu bytes\n", client->remoteText, dataSize);
	}
	switch (server->options.mode) {
		case HostMode_Echo:
		{
			bool written = HostClientWrite(client, data, dataSize);
			return(written);
		}
		case HostMode_Discard:
			return(true);
		case HostMode_Print:
			HostPrintData(client->remoteText, data, dataSize);
			return(true);
		case HostMode_Qmp:
		{
			bool handled = HostQmpReceive(client, data, dataSize);
			return(handled);
		}
		default:
			return(false);
	}
}

// Prepares a client slot for a new connection and greets the client in the QMP mode
static bool HostClientStart(HostClient *client) {
	HostServer *server = client->server;
	client->outgoingSize = 0;
	client->outgoingOffset = 0;
	client->qmpObjectLength = 0;
	client->qmpDepth = 0;
	client->qmpInString = false;
	client->qmpEscaped = false;
	client->qmpNegotiated = false;
	client->qmpEventCount = 0;
	client->closeRequested = false;
	fplConsoleFormatOut("[%s] connected\n", client->remoteText);
	if (server->options.mode == HostMode_Qmp) {
		size_t greetingLength = fplGetStringLength(hostQmpGreeting);
		bool written = HostClientWrite(client, hostQmpGreeting, greetingLength);
		return(written);
	}
	return(true);
}

static void HostClientClose(HostClient *client, const char *reason) {
	fplConsoleFormatOut("[%s] disconnected: %s\n", client->remoteText, reason);
	fplNetworkSocketClose(&client->networkSocket);
	client->thread = fpl_null;
	fplAtomicStoreS32(&client->state, HostClientState_Free);
}

static HostClient *HostFindFreeClient(HostServer *server) {
	for (uint32_t clientIndex = 0; clientIndex < server->options.maxClients; ++clientIndex) {
		HostClient *client = &server->clients[clientIndex];
		int32_t state = fplAtomicLoadS32(&client->state);
		if (state == HostClientState_Free) {
			return(client);
		}
	}
	return(fpl_null);
}

// Accepts one waiting connection, a full host closes it right away; returns the new client or null
static HostClient *HostAcceptClient(HostServer *server, const fplNetworkSocketFlags clientFlags) {
	fplNetworkSocket acceptedSocket = fplZeroInit;
	fplNetworkEndpoint remoteEndpoint = fplZeroInit;
	fplNetworkResult acceptResult = fplNetworkSocketAccept(&server->listenSocket, clientFlags, &acceptedSocket, &remoteEndpoint);
	if (acceptResult == fplNetworkResult_WouldBlock) {
		return(fpl_null);
	}
	if (acceptResult != fplNetworkResult_Success) {
		HostPrintResult("Accept", acceptResult);
		return(fpl_null);
	}
	HostClient *client = HostFindFreeClient(server);
	if (client == fpl_null) {
		char endpointText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
		fplNetworkFormatEndpoint(&remoteEndpoint, endpointText, sizeof(endpointText));
		fplConsoleFormatOut("[%s] rejected: %u clients are connected already\n", endpointText, (unsigned)server->options.maxClients);
		fplNetworkSocketClose(&acceptedSocket);
		return(fpl_null);
	}
	// The id is given here on the main thread, the client threads never share a counter
	client->networkSocket = acceptedSocket;
	client->remoteEndpoint = remoteEndpoint;
	client->id = ++server->nextClientId;
	if (remoteEndpoint.family == fplNetworkAddressFamily_Local) {
		// A local client has no path of its own
		fplStringFormat(client->remoteText, sizeof(client->remoteText), "client %u", (unsigned)client->id);
	} else {
		char endpointText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
		fplNetworkFormatEndpoint(&remoteEndpoint, endpointText, sizeof(endpointText));
		fplStringFormat(client->remoteText, sizeof(client->remoteText), "client %u %s", (unsigned)client->id, endpointText);
	}
	return(client);
}

//
// Poll mode: one thread, non-blocking sockets
//

// Receives what a client has sent, false when the client must be disconnected
static bool HostPollClientReceive(HostClient *client, const char **outReason) {
	uint8_t buffer[HOST_STREAM_BUFFER_SIZE];
	size_t receivedSize = 0;
	fplNetworkResult receiveResult = fplNetworkSocketReceive(&client->networkSocket, buffer, sizeof(buffer), fplNetworkReceiveFlags_None, &receivedSize);
	if (receiveResult == fplNetworkResult_WouldBlock) {
		return(true);
	}
	if (receiveResult != fplNetworkResult_Success) {
		*outReason = fplNetworkGetResultName(receiveResult);
		return(false);
	}
	bool handled = HostClientHandleData(client, buffer, receivedSize);
	if (!handled) {
		*outReason = "the client does not read fast enough or broke the protocol";
		return(false);
	}
	return(true);
}

static void HostRunPollStream(HostServer *server) {
	const size_t listenEntryIndex = 0;
	const size_t firstClientEntryIndex = 1;
	size_t entryCount = firstClientEntryIndex + server->options.maxClients;
	fplTimestamp startTime = fplTimestampQuery();
	while (!HostIsStopRequested(server)) {
		// The listen socket first, then every connected client
		fplNetworkPollEntry *listenEntry = &server->pollEntries[listenEntryIndex];
		listenEntry->networkSocket = &server->listenSocket;
		listenEntry->requestedFlags = fplNetworkPollFlags_Read;
		listenEntry->returnedFlags = fplNetworkPollFlags_None;
		for (uint32_t clientIndex = 0; clientIndex < server->options.maxClients; ++clientIndex) {
			HostClient *client = &server->clients[clientIndex];
			fplNetworkPollEntry *entry = &server->pollEntries[firstClientEntryIndex + clientIndex];
			entry->userData = client;
			entry->returnedFlags = fplNetworkPollFlags_None;
			int32_t state = fplAtomicLoadS32(&client->state);
			if (state != HostClientState_Running) {
				entry->networkSocket = fpl_null;
				continue;
			}
			entry->networkSocket = &client->networkSocket;
			entry->requestedFlags = fplNetworkPollFlags_None;
			size_t queuedSize = client->outgoingSize - client->outgoingOffset;
			size_t freeSize = sizeof(client->outgoing) - queuedSize;
			// A client that does not read is not read either, until its queue has room for another receive
			if (freeSize >= HOST_STREAM_BUFFER_SIZE && !client->closeRequested) {
				entry->requestedFlags |= fplNetworkPollFlags_Read;
			}
			if (queuedSize > 0) {
				entry->requestedFlags |= fplNetworkPollFlags_Write;
			}
		}

		size_t readyCount = 0;
		fplNetworkResult pollResult = fplNetworkPoll(server->pollEntries, entryCount, hostWakeupInterval, &readyCount);
		if (pollResult != fplNetworkResult_Success && pollResult != fplNetworkResult_Timeout) {
			HostPrintResult("Poll", pollResult);
			break;
		}

		for (uint32_t clientIndex = 0; clientIndex < server->options.maxClients; ++clientIndex) {
			HostClient *client = &server->clients[clientIndex];
			fplNetworkPollEntry *entry = &server->pollEntries[firstClientEntryIndex + clientIndex];
			if (entry->networkSocket == fpl_null) {
				continue;
			}
			const char *closeReason = fpl_null;
			bool isFine = true;
			if ((entry->returnedFlags & (fplNetworkPollFlags_Read | fplNetworkPollFlags_HangUp | fplNetworkPollFlags_Error)) != fplNetworkPollFlags_None) {
				isFine = HostPollClientReceive(client, &closeReason);
			}
			if (isFine && server->options.mode == HostMode_Qmp) {
				isFine = HostQmpUpdateEvents(client);
				if (!isFine) {
					closeReason = "the client does not read its events";
				}
			}
			if (isFine) {
				fplNetworkResult flushResult = HostClientFlush(client);
				if (flushResult != fplNetworkResult_Success) {
					closeReason = fplNetworkGetResultName(flushResult);
					isFine = false;
				}
			}
			if (isFine && client->closeRequested && client->outgoingSize == 0) {
				closeReason = "QMP quit";
				isFine = false;
			}
			if (!isFine) {
				HostClientClose(client, closeReason);
			}
		}

		if ((listenEntry->returnedFlags & fplNetworkPollFlags_Read) == fplNetworkPollFlags_Read) {
			HostClient *client = HostAcceptClient(server, fplNetworkSocketFlags_NonBlocking);
			if (client != fpl_null) {
				fplAtomicStoreS32(&client->state, HostClientState_Running);
				bool started = HostClientStart(client);
				if (!started) {
					HostClientClose(client, "the greeting could not be queued");
				}
			}
		}

		if (server->options.runSeconds > 0) {
			fplTimestamp now = fplTimestampQuery();
			double elapsedSeconds = fplTimestampElapsed(startTime, now);
			if (elapsedSeconds >= (double)server->options.runSeconds) {
				break;
			}
		}
	}
	for (uint32_t clientIndex = 0; clientIndex < server->options.maxClients; ++clientIndex) {
		HostClient *client = &server->clients[clientIndex];
		int32_t state = fplAtomicLoadS32(&client->state);
		if (state == HostClientState_Running) {
			HostClientClose(client, "the host stops");
		}
	}
}

static void HostRunPollDatagram(HostServer *server) {
	static uint8_t datagram[HOST_DATAGRAM_BUFFER_SIZE];
	fplTimestamp startTime = fplTimestampQuery();
	while (!HostIsStopRequested(server)) {
		fplNetworkPollEntry entry = fplZeroInit;
		entry.networkSocket = &server->listenSocket;
		entry.requestedFlags = fplNetworkPollFlags_Read;
		size_t readyCount = 0;
		fplNetworkResult pollResult = fplNetworkPoll(&entry, 1, hostWakeupInterval, &readyCount);
		if (pollResult != fplNetworkResult_Success && pollResult != fplNetworkResult_Timeout) {
			HostPrintResult("Poll", pollResult);
			break;
		}
		// Read every waiting datagram, a datagram larger than the buffer cannot exist
		while (pollResult == fplNetworkResult_Success) {
			fplNetworkEndpoint senderEndpoint = fplZeroInit;
			size_t receivedSize = 0;
			fplNetworkResult receiveResult = fplNetworkSocketReceiveFrom(&server->listenSocket, datagram, sizeof(datagram), fplNetworkReceiveFlags_None, &senderEndpoint, &receivedSize);
			if (receiveResult == fplNetworkResult_WouldBlock) {
				break;
			}
			if (receiveResult != fplNetworkResult_Success) {
				HostPrintResult("Receive", receiveResult);
				break;
			}
			char senderText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
			fplNetworkFormatEndpoint(&senderEndpoint, senderText, sizeof(senderText));
			if (server->options.verbose) {
				fplConsoleFormatOut("[%s] received a datagram of %zu bytes\n", senderText, receivedSize);
			}
			if (server->options.mode == HostMode_Print) {
				HostPrintData(senderText, datagram, receivedSize);
			} else if (server->options.mode == HostMode_Echo) {
				// A datagram goes back in one piece or not at all, a full send buffer drops it as UDP may
				size_t sentSize = 0;
				fplNetworkResult sendResult = fplNetworkSocketSendTo(&server->listenSocket, datagram, receivedSize, &senderEndpoint, &sentSize);
				if (sendResult != fplNetworkResult_Success) {
					const char *resultName = fplNetworkGetResultName(sendResult);
					fplConsoleFormatOut("[%s] echo dropped: %s\n", senderText, resultName);
				}
			}
		}
		if (server->options.runSeconds > 0) {
			fplTimestamp now = fplTimestampQuery();
			double elapsedSeconds = fplTimestampElapsed(startTime, now);
			if (elapsedSeconds >= (double)server->options.runSeconds) {
				break;
			}
		}
	}
}

//
// Threads mode: one thread per client, blocking sockets
//
static void HostClientThreadProc(const fplThreadHandle *thread, void *data) {
	(void)thread;
	HostClient *client = (HostClient *)data;
	HostServer *server = client->server;
	const char *closeReason = "the host stops";
	bool started = HostClientStart(client);
	if (!started) {
		closeReason = "the greeting could not be sent";
	}
	// The receive timeout lets the thread look at the stop request and send the QMP events
	fplNetworkSocketSetOption(&client->networkSocket, fplNetworkSocketOption_ReceiveTimeout, (int32_t)hostWakeupInterval);
	uint8_t buffer[HOST_STREAM_BUFFER_SIZE];
	while (started && !HostIsStopRequested(server)) {
		size_t receivedSize = 0;
		fplNetworkResult receiveResult = fplNetworkSocketReceive(&client->networkSocket, buffer, sizeof(buffer), fplNetworkReceiveFlags_None, &receivedSize);
		if (receiveResult == fplNetworkResult_Success) {
			bool handled = HostClientHandleData(client, buffer, receivedSize);
			if (!handled) {
				closeReason = "the connection broke or the client broke the protocol";
				break;
			}
		} else if (receiveResult != fplNetworkResult_Timeout) {
			closeReason = fplNetworkGetResultName(receiveResult);
			break;
		}
		if (server->options.mode == HostMode_Qmp) {
			bool sentEvents = HostQmpUpdateEvents(client);
			if (!sentEvents) {
				closeReason = "the events could not be sent";
				break;
			}
		}
		if (client->closeRequested) {
			closeReason = "QMP quit";
			break;
		}
	}
	// A stopping host shuts the socket down, whatever failed then is no fault of the client
	if (HostIsStopRequested(server)) {
		closeReason = "the host stops";
	}
	fplConsoleFormatOut("[%s] thread ends: %s\n", client->remoteText, closeReason);
	// The main thread closes the socket after it has waited for this thread
	fplAtomicStoreS32(&client->state, HostClientState_Finished);
}

// Waits for the threads that have finished and frees their slots
static void HostCollectFinishedThreads(HostServer *server) {
	for (uint32_t clientIndex = 0; clientIndex < server->options.maxClients; ++clientIndex) {
		HostClient *client = &server->clients[clientIndex];
		int32_t state = fplAtomicLoadS32(&client->state);
		if (state == HostClientState_Finished) {
			fplThreadWaitForOne(client->thread, FPL_TIMEOUT_INFINITE);
			HostClientClose(client, "thread finished");
		}
	}
}

static void HostRunThreads(HostServer *server) {
	fplTimestamp startTime = fplTimestampQuery();
	while (!HostIsStopRequested(server)) {
		// A finished thread is waited for before the next thread is created, FPL may reuse its handle
		HostCollectFinishedThreads(server);

		fplNetworkPollEntry entry = fplZeroInit;
		entry.networkSocket = &server->listenSocket;
		entry.requestedFlags = fplNetworkPollFlags_Read;
		size_t readyCount = 0;
		fplNetworkResult pollResult = fplNetworkPoll(&entry, 1, hostWakeupInterval, &readyCount);
		if (pollResult != fplNetworkResult_Success && pollResult != fplNetworkResult_Timeout) {
			HostPrintResult("Poll", pollResult);
			break;
		}
		if (pollResult == fplNetworkResult_Success) {
			HostClient *client = HostAcceptClient(server, fplNetworkSocketFlags_None);
			if (client != fpl_null) {
				fplAtomicStoreS32(&client->state, HostClientState_Running);
				client->thread = fplThreadCreate(HostClientThreadProc, client);
				if (client->thread == fpl_null) {
					HostClientClose(client, "no thread could be created");
				}
			}
		}

		if (server->options.runSeconds > 0) {
			fplTimestamp now = fplTimestampQuery();
			double elapsedSeconds = fplTimestampElapsed(startTime, now);
			if (elapsedSeconds >= (double)server->options.runSeconds) {
				break;
			}
		}
	}

	// Wake every client thread with a shutdown, then wait for them and close the sockets
	fplAtomicStoreS32(&server->stopRequested, 1);
	for (uint32_t clientIndex = 0; clientIndex < server->options.maxClients; ++clientIndex) {
		HostClient *client = &server->clients[clientIndex];
		int32_t state = fplAtomicLoadS32(&client->state);
		if (state != HostClientState_Free) {
			fplNetworkSocketShutdown(&client->networkSocket, fplNetworkShutdownMode_Both);
		}
	}
	for (uint32_t clientIndex = 0; clientIndex < server->options.maxClients; ++clientIndex) {
		HostClient *client = &server->clients[clientIndex];
		int32_t state = fplAtomicLoadS32(&client->state);
		if (state != HostClientState_Free) {
			fplThreadWaitForOne(client->thread, FPL_TIMEOUT_INFINITE);
			HostClientClose(client, "the host stops");
		}
	}
}

//
// Startup
//

// A local socket file that is left from a host that has ended is deleted, a file another host listens on is kept
static bool HostRemoveStaleLocalSocket(const fplNetworkEndpoint *localEndpoint) {
	fplNetworkSocket probe = fplZeroInit;
	fplNetworkResult createResult = fplNetworkSocketCreate(fplNetworkAddressFamily_Local, fplNetworkSocketType_Stream, fplNetworkSocketFlags_None, &probe);
	if (createResult != fplNetworkResult_Success) {
		return(false);
	}
	fplNetworkResult connectResult = fplNetworkSocketConnect(&probe, localEndpoint);
	fplNetworkSocketClose(&probe);
	if (connectResult == fplNetworkResult_ConnectionRefused) {
		fplConsoleFormatOut("Deleting the stale socket file '%s'\n", localEndpoint->localPath);
		bool deleted = fplFileDelete(localEndpoint->localPath);
		return(deleted);
	}
	if (connectResult == fplNetworkResult_Success) {
		fplConsoleFormatError("Another host listens on '%s' already\n", localEndpoint->localPath);
	}
	return(false);
}

static bool HostOpenListenSocket(HostServer *server) {
	const HostOptions *options = &server->options;
	fplNetworkSocketType socketType = (options->transport == HostTransport_Udp) ? fplNetworkSocketType_Datagram : fplNetworkSocketType_Stream;
	fplNetworkSocketFlags socketFlags = fplNetworkSocketFlags_NonBlocking;
	if (options->reuseAddress) {
		socketFlags |= fplNetworkSocketFlags_ReuseAddress;
	}
	if (options->dualStack) {
		socketFlags |= fplNetworkSocketFlags_DualStack;
	}
	fplNetworkResult createResult = fplNetworkSocketCreate(options->bindEndpoint.family, socketType, socketFlags, &server->listenSocket);
	if (createResult != fplNetworkResult_Success) {
		HostPrintResult("Creating the socket", createResult);
		return(false);
	}
	fplNetworkResult bindResult = fplNetworkSocketBind(&server->listenSocket, &options->bindEndpoint);
	if (bindResult == fplNetworkResult_AddressInUse && options->transport == HostTransport_Local) {
		bool removed = HostRemoveStaleLocalSocket(&options->bindEndpoint);
		if (removed) {
			bindResult = fplNetworkSocketBind(&server->listenSocket, &options->bindEndpoint);
		}
	}
	if (bindResult != fplNetworkResult_Success) {
		HostPrintResult("Binding", bindResult);
		return(false);
	}
	if (socketType == fplNetworkSocketType_Stream) {
		fplNetworkResult listenResult = fplNetworkSocketListen(&server->listenSocket, hostDefaultBacklog);
		if (listenResult != fplNetworkResult_Success) {
			HostPrintResult("Listening", listenResult);
			return(false);
		}
	}
	return(true);
}

static int HostRun(HostServer *server) {
	const HostOptions *options = &server->options;
	bool opened = HostOpenListenSocket(server);
	if (!opened) {
		fplNetworkSocketClose(&server->listenSocket);
		return(hostExitCodeFailure);
	}
	fplNetworkEndpoint boundEndpoint = fplZeroInit;
	fplNetworkSocketGetLocalEndpoint(&server->listenSocket, &boundEndpoint);
	char boundText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
	fplNetworkFormatEndpoint(&boundEndpoint, boundText, sizeof(boundText));
	const char *transportName = HostGetTransportName(options->transport);
	const char *modeName = HostGetModeName(options->mode);
	const char *ioName = (options->io == HostIo_Threads) ? "one thread per client" : "one thread with poll";
	fplConsoleFormatOut("Listening on %s (%s), mode %s, %s, up to %u clients\n", boundText, transportName, modeName, ioName, (unsigned)options->maxClients);
	if (options->runSeconds > 0) {
		fplConsoleFormatOut("Stopping after %u seconds\n", (unsigned)options->runSeconds);
	} else {
		fplConsoleOut("Press Ctrl+C to stop\n");
	}

	server->startTime = fplTimestampQuery();
	if (options->transport == HostTransport_Udp) {
		HostRunPollDatagram(server);
	} else if (options->io == HostIo_Threads) {
		HostRunThreads(server);
	} else {
		HostRunPollStream(server);
	}

	fplNetworkSocketClose(&server->listenSocket);
	if (options->transport == HostTransport_Local) {
		// The socket file stays after the close, the host that made it removes it
		fplFileDelete(options->bindEndpoint.localPath);
	}
	fplConsoleOut("Host stopped\n");
	return(0);
}

int main(int argc, char **argv) {
	HostServer server = fplZeroInit;
	bool showHelp = false;
	bool parsed = HostParseArguments(argc, argv, &server.options, &showHelp);
	if (!parsed) {
		HostPrintUsage();
		return(hostExitCodeArguments);
	}
	if (showHelp) {
		HostPrintUsage();
		return(0);
	}
	if (!fplPlatformInit(fplInitFlags_Console | fplInitFlags_Network, fpl_null)) {
		const char *lastError = fplGetLastError();
		fplConsoleFormatError("Platform initialization failed: %s\n", lastError);
		return(hostExitCodeFailure);
	}

	size_t clientsSize = sizeof(HostClient) * server.options.maxClients;
	size_t pollEntryCount = server.options.maxClients + 1;
	size_t pollEntriesSize = sizeof(fplNetworkPollEntry) * pollEntryCount;
	server.clients = (HostClient *)fplMemoryAllocate(clientsSize);
	server.pollEntries = (fplNetworkPollEntry *)fplMemoryAllocate(pollEntriesSize);
	int exitCode = hostExitCodeFailure;
	if (server.clients != fpl_null && server.pollEntries != fpl_null) {
		for (uint32_t clientIndex = 0; clientIndex < server.options.maxClients; ++clientIndex) {
			server.clients[clientIndex].server = &server;
		}
		exitCode = HostRun(&server);
	} else {
		fplConsoleError("Out of memory\n");
	}
	fplMemoryFree(server.pollEntries);
	fplMemoryFree(server.clients);
	fplPlatformRelease();
	return(exitCode);
}
