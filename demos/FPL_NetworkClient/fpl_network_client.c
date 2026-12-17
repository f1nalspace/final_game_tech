/*
-------------------------------------------------------------------------------
Name:
	FPL-Demo | Network Client

Description:
	A Console Application demonstrating a client on top of the FPL network API.

	It connects over TCP, UDP or a local socket, blocking or non-blocking,
	sends text, prints the answers and can check them for scripts. It also
	resolves host names, pings hosts, sends UDP broadcasts and talks the QEMU
	machine protocol (QMP): greeting, capabilities negotiation, one command and
	the events in between.

	Everything is chosen by arguments, see --help. FPL_NetworkHost is the
	matching server, its QMP imitation lets the QMP session be tried without
	QEMU.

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

// Number of characters of the text to send after the escapes are resolved
#define CLIENT_SEND_BUFFER_SIZE 4096
// Number of bytes received in one go, also the largest datagram the client takes
#define CLIENT_RECEIVE_BUFFER_SIZE 65536
// Number of characters of the received text kept for --expect
#define CLIENT_EXPECT_HISTORY_SIZE 65536
// Number of characters of the largest QMP reply or event
#define CLIENT_QMP_OBJECT_MAX_LENGTH 65536
// Number of characters of a QMP command line the client sends
#define CLIENT_QMP_COMMAND_MAX_LENGTH 4096
// Number of endpoints taken from the name resolution
#define CLIENT_MAX_ENDPOINT_COUNT 16

// Milliseconds a connect may take without --connect-timeout
static const int32_t clientDefaultConnectTimeout = 5000;
// Milliseconds of silence after which the client stops waiting for answers, without --timeout
static const int32_t clientDefaultReceiveTimeout = 2000;
// Milliseconds between two connect rounds with --retry
static const uint32_t clientRetryPauseInMilliseconds = 500;
// Number of pings without --count
static const uint32_t clientDefaultPingCount = 4;
// Milliseconds between two pings
static const uint32_t clientPingIntervalInMilliseconds = 1000;
// Milliseconds a ping waits for its reply
static const fplTimeoutValue clientPingTimeout = 2000;
// Highest number --repeat and --count accept
static const uint32_t clientMaxRepeatCount = 1000000;
// Highest number of milliseconds or seconds any time argument accepts
static const uint32_t clientMaxTimeValue = INT32_MAX;
// Highest payload size of a ping
static const uint32_t clientMaxPingPayloadSize = 65500;
// Exit code for invalid arguments
static const int clientExitCodeArguments = 2;
// Exit code for a failure: no connection, an error reply or a missing --expect text
static const int clientExitCodeFailure = 1;

typedef enum ClientAction {
	// Connect, send and print the answers
	ClientAction_Connect = 0,
	// Send one UDP broadcast and print the answers
	ClientAction_Broadcast,
	// Print the endpoints of a host name
	ClientAction_Resolve,
	// Ping a host
	ClientAction_Ping,
	// Run a QMP session
	ClientAction_Qmp,
} ClientAction;

typedef struct ClientOptions {
	char hostName[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
	const char *target;
	const char *localPath;
	const char *sendText;
	const char *expectText;
	const char *qmpCommand;
	const char *qmpArguments;
	ClientAction action;
	fplNetworkAddressFamily family;
	fplNetworkSocketType socketType;
	uint32_t connectTimeout;
	uint32_t receiveTimeout;
	uint32_t retrySeconds;
	uint32_t repeatCount;
	uint32_t intervalInMilliseconds;
	uint32_t pingCount;
	uint32_t pingPayloadSize;
	uint32_t qmpListenSeconds;
	uint16_t port;
	bool nonBlocking;
	bool verbose;
} ClientOptions;

typedef struct ClientState {
	ClientOptions options;
	fplNetworkSocket networkSocket;
	// What has arrived so far, searched for --expect
	char history[CLIENT_EXPECT_HISTORY_SIZE];
	size_t historyLength;
	bool expectFound;
	// The QMP object that is being received
	char qmpObject[CLIENT_QMP_OBJECT_MAX_LENGTH];
	size_t qmpObjectLength;
	int32_t qmpDepth;
	bool qmpInString;
	bool qmpEscaped;
} ClientState;

//
// Arguments
//
static void ClientPrintUsage(void) {
	fplConsoleOut("Usage: FPL_NetworkClient <action> [options]\n");
	fplConsoleOut("Actions:\n");
	fplConsoleOut("  --connect <host:port>    Connect to a host name or numeric endpoint, e.g. localhost:7777 or [::1]:7777\n");
	fplConsoleOut("  --local <path>           Connect to a local socket file (AF_UNIX), e.g. the QMP socket of QEMU\n");
	fplConsoleOut("  --broadcast <port|ip:port> Send --send as UDP broadcast, to 255.255.255.255 for a bare port\n");
	fplConsoleOut("  --resolve <name>         Print the endpoints of a host name\n");
	fplConsoleOut("  --ping <host>            Ping a host with ICMP echo requests\n");
	fplConsoleOut("Connection options:\n");
	fplConsoleOut("  --tcp | --udp            Transport for --connect, default TCP\n");
	fplConsoleOut("  --family any|ipv4|ipv6   Address family for host names, default any\n");
	fplConsoleOut("  --nonblocking            Connect, send and receive non-blocking with fplNetworkPoll()\n");
	fplConsoleOut("  --connect-timeout <ms>   Time a connect may take, default 5000\n");
	fplConsoleOut("  --retry <seconds>        Keep trying to connect for that long, e.g. while QEMU starts\n");
	fplConsoleOut("  --timeout <ms>           Stop waiting for answers after that much silence, default 2000\n");
	fplConsoleOut("Data options:\n");
	fplConsoleOut("  --send <text>            Text to send, \\n \\r \\t \\\\ and \\xNN are escapes\n");
	fplConsoleOut("  --repeat <n>             Send the text n times, default 1\n");
	fplConsoleOut("  --interval <ms>          Pause between two sends, default 0\n");
	fplConsoleOut("  --expect <text>          Exit code 0 only when the answers contain the text\n");
	fplConsoleOut("Ping options:\n");
	fplConsoleOut("  --count <n>              Number of pings, default 4\n");
	fplConsoleOut("  --payload <bytes>        Payload size of a ping, default 32\n");
	fplConsoleOut("QMP options (with --connect or --local):\n");
	fplConsoleOut("  --qmp                    Greeting, qmp_capabilities and one command, events are printed\n");
	fplConsoleOut("  --qmp-command <name>     Command to execute, default query-status\n");
	fplConsoleOut("  --qmp-arguments <json>   Arguments object of the command, e.g. {\"command-line\": \"info status\"}\n");
	fplConsoleOut("  --qmp-listen <seconds>   Keep printing events for that long after the reply\n");
	fplConsoleOut("Other:\n");
	fplConsoleOut("  --verbose                Print every connect attempt, send and receive\n");
	fplConsoleOut("  --help                   Print this help\n");
}

// Parses a number from the minimum to the maximum, false for any other text
static bool ClientParseNumber(const char *text, const uint32_t minValue, const uint32_t maxValue, uint32_t *outValue) {
	int32_t value = fplStringToS32(text);
	if (value < 0 || (uint32_t)value < minValue || (uint32_t)value > maxValue) {
		return(false);
	}
	// fplStringToS32 gives zero for text that is no number
	if (value == 0 && !fplIsStringEqual(text, "0")) {
		return(false);
	}
	*outValue = (uint32_t)value;
	return(true);
}

static bool ClientParseFamily(const char *text, fplNetworkAddressFamily *outFamily) {
	if (fplIsStringEqual(text, "any")) {
		*outFamily = fplNetworkAddressFamily_None;
	} else if (fplIsStringEqual(text, "ipv4")) {
		*outFamily = fplNetworkAddressFamily_IPv4;
	} else if (fplIsStringEqual(text, "ipv6")) {
		*outFamily = fplNetworkAddressFamily_IPv6;
	} else {
		return(false);
	}
	return(true);
}

// Splits "host:port" or "[host]:port" into the host and the port, prints the reason when the text is invalid
static bool ClientSplitTarget(const char *target, char *outHostName, const size_t maxHostNameLen, uint16_t *outPort) {
	const char *portSeparator = fpl_null;
	for (const char *p = target; *p != 0; ++p) {
		if (*p == ':') {
			portSeparator = p;
		}
	}
	if (portSeparator == fpl_null || portSeparator == target) {
		fplConsoleFormatError("'%s' has no port, e.g. localhost:7777\n", target);
		return(false);
	}
	const char *portText = portSeparator + 1;
	uint32_t port = 0;
	const uint32_t minPort = 1;
	bool isPort = ClientParseNumber(portText, minPort, UINT16_MAX, &port);
	if (!isPort) {
		fplConsoleFormatError("'%s' is no valid port\n", portText);
		return(false);
	}
	const char *hostStart = target;
	size_t hostLength = (size_t)(portSeparator - target);
	// Brackets around the host are needed for IPv6 addresses and allowed for names, e.g. [::1]:7777
	const size_t bracketCount = 2;
	if (hostLength >= bracketCount && hostStart[0] == '[' && hostStart[hostLength - 1] == ']') {
		++hostStart;
		hostLength -= bracketCount;
	}
	if (hostLength == 0 || hostLength >= maxHostNameLen) {
		fplConsoleFormatError("'%s' has no valid host\n", target);
		return(false);
	}
	fplCopyStringLen(hostStart, hostLength, outHostName, maxHostNameLen);
	*outPort = (uint16_t)port;
	return(true);
}

// Sets the action once, a second action is an error
static bool ClientSetAction(ClientOptions *options, bool *hasAction, const ClientAction action, const char *target) {
	if (*hasAction) {
		fplConsoleError("Only one of --connect, --local, --broadcast, --resolve and --ping is allowed\n");
		return(false);
	}
	*hasAction = true;
	options->action = action;
	options->target = target;
	return(true);
}

// Returns false and prints the reason when an argument is invalid
static bool ClientParseArguments(const int argc, char **argv, ClientOptions *outOptions, bool *outShowHelp) {
	const uint32_t minRepeatCount = 1;
	const uint32_t minTimeValue = 0;
	const uint32_t minPingPayloadSize = 0;
	bool hasAction = false;
	bool isQmp = false;
	fplClearStruct(outOptions);
	outOptions->family = fplNetworkAddressFamily_None;
	outOptions->socketType = fplNetworkSocketType_Stream;
	outOptions->connectTimeout = (uint32_t)clientDefaultConnectTimeout;
	outOptions->receiveTimeout = (uint32_t)clientDefaultReceiveTimeout;
	outOptions->repeatCount = 1;
	outOptions->pingCount = clientDefaultPingCount;
	outOptions->qmpCommand = "query-status";
	*outShowHelp = false;
	for (int argIndex = 1; argIndex < argc; ++argIndex) {
		const char *arg = argv[argIndex];
		bool hasValue = (argIndex + 1) < argc;
		const char *value = hasValue ? argv[argIndex + 1] : fpl_null;
		bool isValid = true;
		bool takesValue = true;
		if (fplIsStringEqual(arg, "--help")) {
			*outShowHelp = true;
			return(true);
		} else if (fplIsStringEqual(arg, "--tcp")) {
			outOptions->socketType = fplNetworkSocketType_Stream;
			takesValue = false;
		} else if (fplIsStringEqual(arg, "--udp")) {
			outOptions->socketType = fplNetworkSocketType_Datagram;
			takesValue = false;
		} else if (fplIsStringEqual(arg, "--nonblocking")) {
			outOptions->nonBlocking = true;
			takesValue = false;
		} else if (fplIsStringEqual(arg, "--qmp")) {
			isQmp = true;
			takesValue = false;
		} else if (fplIsStringEqual(arg, "--verbose")) {
			outOptions->verbose = true;
			takesValue = false;
		} else if (!hasValue) {
			fplConsoleFormatError("Unknown argument or missing value: '%s'\n", arg);
			return(false);
		} else if (fplIsStringEqual(arg, "--connect")) {
			isValid = ClientSetAction(outOptions, &hasAction, ClientAction_Connect, value);
		} else if (fplIsStringEqual(arg, "--local")) {
			isValid = ClientSetAction(outOptions, &hasAction, ClientAction_Connect, fpl_null);
			outOptions->localPath = value;
		} else if (fplIsStringEqual(arg, "--broadcast")) {
			isValid = ClientSetAction(outOptions, &hasAction, ClientAction_Broadcast, value);
		} else if (fplIsStringEqual(arg, "--resolve")) {
			isValid = ClientSetAction(outOptions, &hasAction, ClientAction_Resolve, value);
		} else if (fplIsStringEqual(arg, "--ping")) {
			isValid = ClientSetAction(outOptions, &hasAction, ClientAction_Ping, value);
		} else if (fplIsStringEqual(arg, "--family")) {
			isValid = ClientParseFamily(value, &outOptions->family);
		} else if (fplIsStringEqual(arg, "--connect-timeout")) {
			isValid = ClientParseNumber(value, minTimeValue, clientMaxTimeValue, &outOptions->connectTimeout);
		} else if (fplIsStringEqual(arg, "--retry")) {
			isValid = ClientParseNumber(value, minTimeValue, clientMaxTimeValue, &outOptions->retrySeconds);
		} else if (fplIsStringEqual(arg, "--timeout")) {
			isValid = ClientParseNumber(value, minTimeValue, clientMaxTimeValue, &outOptions->receiveTimeout);
		} else if (fplIsStringEqual(arg, "--send")) {
			outOptions->sendText = value;
		} else if (fplIsStringEqual(arg, "--repeat")) {
			isValid = ClientParseNumber(value, minRepeatCount, clientMaxRepeatCount, &outOptions->repeatCount);
		} else if (fplIsStringEqual(arg, "--interval")) {
			isValid = ClientParseNumber(value, minTimeValue, clientMaxTimeValue, &outOptions->intervalInMilliseconds);
		} else if (fplIsStringEqual(arg, "--expect")) {
			outOptions->expectText = value;
		} else if (fplIsStringEqual(arg, "--count")) {
			isValid = ClientParseNumber(value, minRepeatCount, clientMaxRepeatCount, &outOptions->pingCount);
		} else if (fplIsStringEqual(arg, "--payload")) {
			isValid = ClientParseNumber(value, minPingPayloadSize, clientMaxPingPayloadSize, &outOptions->pingPayloadSize);
		} else if (fplIsStringEqual(arg, "--qmp-command")) {
			outOptions->qmpCommand = value;
		} else if (fplIsStringEqual(arg, "--qmp-arguments")) {
			outOptions->qmpArguments = value;
		} else if (fplIsStringEqual(arg, "--qmp-listen")) {
			isValid = ClientParseNumber(value, minTimeValue, clientMaxTimeValue, &outOptions->qmpListenSeconds);
		} else {
			fplConsoleFormatError("Unknown argument: '%s'\n", arg);
			return(false);
		}
		if (!isValid) {
			fplConsoleFormatError("Invalid value '%s' for %s\n", value, arg);
			return(false);
		}
		if (takesValue) {
			++argIndex;
		}
	}
	if (!hasAction) {
		fplConsoleError("Missing action: --connect, --local, --broadcast, --resolve or --ping\n");
		return(false);
	}
	if (isQmp) {
		if (outOptions->action != ClientAction_Connect || outOptions->socketType != fplNetworkSocketType_Stream) {
			fplConsoleError("--qmp needs --connect or --local over a stream\n");
			return(false);
		}
		outOptions->action = ClientAction_Qmp;
	}
	bool hasTarget = (outOptions->action == ClientAction_Connect || outOptions->action == ClientAction_Qmp) && outOptions->localPath == fpl_null;
	if (hasTarget) {
		bool isTarget = ClientSplitTarget(outOptions->target, outOptions->hostName, sizeof(outOptions->hostName), &outOptions->port);
		if (!isTarget) {
			return(false);
		}
	}
	if (outOptions->action == ClientAction_Broadcast && outOptions->sendText == fpl_null) {
		fplConsoleError("--broadcast needs --send\n");
		return(false);
	}
	if (outOptions->localPath != fpl_null && outOptions->socketType == fplNetworkSocketType_Datagram) {
		fplConsoleError("--local is a stream, Windows has no local datagram sockets\n");
		return(false);
	}
	return(true);
}

//
// Printing
//

// Prints received bytes as text, every byte that is not printable as \xNN, so binary data cannot garble the console
static void ClientPrintData(const char *prefix, const uint8_t *data, const size_t dataSize) {
	const char *hexDigits = "0123456789abcdef";
	const uint8_t firstPrintable = 0x20;
	const uint8_t lastPrintable = 0x7E;
	const size_t escapedCharCount = 4;
	static char line[CLIENT_RECEIVE_BUFFER_SIZE * 4 + 1];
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
	fplConsoleFormatOut("%s %zu bytes: %s\n", prefix, dataSize, line);
}

static void ClientPrintResult(const char *what, const fplNetworkResult result) {
	const char *resultName = fplNetworkGetResultName(result);
	int32_t nativeError = fplNetworkGetLastNativeError();
	fplConsoleFormatError("%s failed: %s (native error %d)\n", what, resultName, (int)nativeError);
}

// The value of a hexadecimal digit or -1
static int ClientHexDigitValue(const char c) {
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

// Resolves the escapes \n, \r, \t, \\ and \xNN of a command line text, so binary data can be sent as well
static size_t ClientUnescape(const char *text, char *outBuffer, const size_t maxBufferSize) {
	const int bitsPerHexDigit = 4;
	size_t length = 0;
	for (const char *p = text; *p != 0 && length + 1 < maxBufferSize; ++p) {
		char c = *p;
		if (c == '\\' && p[1] == 'x') {
			int highValue = ClientHexDigitValue(p[2]);
			int lowValue = (highValue >= 0) ? ClientHexDigitValue(p[3]) : -1;
			if (highValue >= 0 && lowValue >= 0) {
				outBuffer[length++] = (char)((highValue << bitsPerHexDigit) | lowValue);
				p += 3;
				continue;
			}
		}
		if (c == '\\' && p[1] != 0) {
			++p;
			switch (*p) {
				case 'n':
					c = '\n';
					break;
				case 'r':
					c = '\r';
					break;
				case 't':
					c = '\t';
					break;
				default:
					c = *p;
					break;
			}
		}
		outBuffer[length++] = c;
	}
	outBuffer[length] = 0;
	return(length);
}

// Whether a text contains another text, FPL has no substring search
static bool ClientContainsText(const char *text, const size_t textLength, const char *searchText) {
	size_t searchLength = fplGetStringLength(searchText);
	if (searchLength == 0) {
		return(true);
	}
	for (size_t start = 0; start + searchLength <= textLength; ++start) {
		bool isEqual = fplIsStringEqualLen(text + start, searchLength, searchText, searchLength);
		if (isEqual) {
			return(true);
		}
	}
	return(false);
}

// Moves bytes to the front of their buffer, source and target may overlap
static void ClientMoveToFront(uint8_t *buffer, const size_t offset, const size_t size) {
	for (size_t byteIndex = 0; byteIndex < size; ++byteIndex) {
		buffer[byteIndex] = buffer[offset + byteIndex];
	}
}

// Keeps what has arrived for --expect, the oldest half is dropped when the history is full
static void ClientRemember(ClientState *state, const uint8_t *data, const size_t dataSize) {
	if (state->options.expectText == fpl_null || state->expectFound) {
		return;
	}
	const size_t historyCapacity = sizeof(state->history) - 1;
	for (size_t byteIndex = 0; byteIndex < dataSize; ++byteIndex) {
		if (state->historyLength == historyCapacity) {
			size_t keptLength = historyCapacity / 2;
			size_t droppedLength = state->historyLength - keptLength;
			ClientMoveToFront((uint8_t *)state->history, droppedLength, keptLength);
			state->historyLength = keptLength;
		}
		state->history[state->historyLength++] = (char)data[byteIndex];
	}
	state->history[state->historyLength] = 0;
	bool isFound = ClientContainsText(state->history, state->historyLength, state->options.expectText);
	if (isFound) {
		state->expectFound = true;
	}
}

//
// Connecting
//

// Resolves the host of the target, a numeric endpoint is taken as it is, which keeps the scope of a link-local IPv6 address
static fplNetworkResult ClientResolveTarget(const ClientOptions *options, fplNetworkEndpoint *outEndpoints, size_t *outEndpointCount) {
	const size_t wholeTextLength = 0;
	bool isNumeric = fplNetworkParseEndpoint(options->target, wholeTextLength, &outEndpoints[0]);
	if (isNumeric) {
		*outEndpointCount = 1;
		return(fplNetworkResult_Success);
	}
	fplNetworkResolveHints hints = fplZeroInit;
	hints.family = options->family;
	size_t foundCount = 0;
	fplNetworkResult resolveResult = fplNetworkResolve(options->hostName, options->port, &hints, outEndpoints, CLIENT_MAX_ENDPOINT_COUNT, &foundCount);
	if (resolveResult != fplNetworkResult_Success) {
		ClientPrintResult("Resolving the host name", resolveResult);
		return(resolveResult);
	}
	*outEndpointCount = fplMin(foundCount, (size_t)CLIENT_MAX_ENDPOINT_COUNT);
	return(fplNetworkResult_Success);
}

// Connects one socket to one endpoint, blocking with the send timeout or non-blocking with a poll
static fplNetworkResult ClientConnectEndpoint(const ClientOptions *options, const fplNetworkEndpoint *endpoint, fplNetworkSocket *outSocket) {
	fplNetworkSocketFlags socketFlags = options->nonBlocking ? fplNetworkSocketFlags_NonBlocking : fplNetworkSocketFlags_None;
	fplNetworkResult createResult = fplNetworkSocketCreate(endpoint->family, options->socketType, socketFlags, outSocket);
	if (createResult != fplNetworkResult_Success) {
		return(createResult);
	}
	if (options->nonBlocking) {
		fplNetworkResult connectResult = fplNetworkSocketConnect(outSocket, endpoint);
		if (connectResult == fplNetworkResult_InProgress) {
			// The connect has finished when the socket is writable, its outcome is the error of the socket
			fplNetworkPollEntry entry = fplZeroInit;
			entry.networkSocket = outSocket;
			entry.requestedFlags = fplNetworkPollFlags_Write;
			size_t readyCount = 0;
			fplNetworkResult pollResult = fplNetworkPoll(&entry, 1, options->connectTimeout, &readyCount);
			if (pollResult == fplNetworkResult_Success) {
				connectResult = fplNetworkSocketGetError(outSocket);
			} else {
				connectResult = pollResult;
			}
		}
		if (connectResult != fplNetworkResult_Success) {
			fplNetworkSocketClose(outSocket);
		}
		return(connectResult);
	}
	// A blocking connect waits up to the send timeout, which is turned off again for the sends
	const int32_t noTimeout = 0;
	fplNetworkSocketSetOption(outSocket, fplNetworkSocketOption_SendTimeout, (int32_t)options->connectTimeout);
	fplNetworkResult connectResult = fplNetworkSocketConnect(outSocket, endpoint);
	if (connectResult != fplNetworkResult_Success) {
		fplNetworkSocketClose(outSocket);
		return(connectResult);
	}
	fplNetworkSocketSetOption(outSocket, fplNetworkSocketOption_SendTimeout, noTimeout);
	return(fplNetworkResult_Success);
}

// Tries every endpoint in the order of the name resolution, with --retry in rounds until the time is up
static bool ClientConnect(ClientState *state) {
	const ClientOptions *options = &state->options;
	fplNetworkEndpoint endpoints[CLIENT_MAX_ENDPOINT_COUNT];
	size_t endpointCount = 0;
	if (options->localPath != fpl_null) {
		bool madeLocal = fplNetworkMakeEndpointLocal(options->localPath, &endpoints[0]);
		if (!madeLocal) {
			fplConsoleFormatError("The local socket path '%s' is empty or too long\n", options->localPath);
			return(false);
		}
		endpointCount = 1;
	} else {
		fplNetworkResult resolveResult = ClientResolveTarget(options, endpoints, &endpointCount);
		if (resolveResult != fplNetworkResult_Success) {
			return(false);
		}
	}
	fplTimestamp startTime = fplTimestampQuery();
	for (;;) {
		for (size_t endpointIndex = 0; endpointIndex < endpointCount; ++endpointIndex) {
			const fplNetworkEndpoint *endpoint = &endpoints[endpointIndex];
			char endpointText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
			fplNetworkFormatEndpoint(endpoint, endpointText, sizeof(endpointText));
			fplNetworkResult connectResult = ClientConnectEndpoint(options, endpoint, &state->networkSocket);
			if (connectResult == fplNetworkResult_Success) {
				const char *transportName = (options->socketType == fplNetworkSocketType_Datagram) ? "UDP" : "a stream";
				const char *blockingName = options->nonBlocking ? "non-blocking" : "blocking";
				fplConsoleFormatOut("Connected to %s over %s, %s\n", endpointText, transportName, blockingName);
				return(true);
			}
			if (options->verbose || options->retrySeconds == 0) {
				const char *resultName = fplNetworkGetResultName(connectResult);
				fplConsoleFormatOut("Connecting to %s: %s\n", endpointText, resultName);
			}
		}
		fplTimestamp now = fplTimestampQuery();
		double elapsedSeconds = fplTimestampElapsed(startTime, now);
		if (elapsedSeconds >= (double)options->retrySeconds) {
			break;
		}
		fplThreadSleep(clientRetryPauseInMilliseconds);
	}
	fplConsoleError("No connection\n");
	return(false);
}

//
// Sending and receiving
//

// Waits until the socket can take more data, for the non-blocking mode
static fplNetworkResult ClientWaitForWrite(const fplNetworkSocket *networkSocket, const fplTimeoutValue timeout) {
	fplNetworkPollEntry entry = fplZeroInit;
	entry.networkSocket = networkSocket;
	entry.requestedFlags = fplNetworkPollFlags_Write;
	size_t readyCount = 0;
	fplNetworkResult pollResult = fplNetworkPoll(&entry, 1, timeout, &readyCount);
	return(pollResult);
}

// Sends everything, a stream may take the data in parts and a non-blocking socket may be full for a while
static fplNetworkResult ClientSendAll(ClientState *state, const void *data, const size_t dataSize) {
	const uint8_t *bytes = (const uint8_t *)data;
	size_t offset = 0;
	do {
		size_t sentSize = 0;
		size_t remainingSize = dataSize - offset;
		fplNetworkResult sendResult = fplNetworkSocketSend(&state->networkSocket, bytes + offset, remainingSize, &sentSize);
		if (sendResult == fplNetworkResult_WouldBlock) {
			fplNetworkResult waitResult = ClientWaitForWrite(&state->networkSocket, state->options.receiveTimeout);
			if (waitResult != fplNetworkResult_Success) {
				return(waitResult);
			}
			continue;
		}
		if (sendResult != fplNetworkResult_Success) {
			return(sendResult);
		}
		offset += sentSize;
		if (state->options.verbose) {
			fplConsoleFormatOut("Sent %zu bytes\n", sentSize);
		}
	} while (offset < dataSize);
	return(fplNetworkResult_Success);
}

// Receives one piece within the timeout: a blocking receive with the receive timeout, or a poll and a non-blocking receive
static fplNetworkResult ClientReceiveOnce(ClientState *state, void *buffer, const size_t maxBufferSize, const uint32_t timeout, size_t *outReceivedSize) {
	*outReceivedSize = 0;
	if (state->options.nonBlocking) {
		fplNetworkPollEntry entry = fplZeroInit;
		entry.networkSocket = &state->networkSocket;
		entry.requestedFlags = fplNetworkPollFlags_Read;
		size_t readyCount = 0;
		fplNetworkResult pollResult = fplNetworkPoll(&entry, 1, timeout, &readyCount);
		if (pollResult != fplNetworkResult_Success) {
			return(pollResult);
		}
		fplNetworkResult receiveResult = fplNetworkSocketReceive(&state->networkSocket, buffer, maxBufferSize, fplNetworkReceiveFlags_None, outReceivedSize);
		if (receiveResult == fplNetworkResult_WouldBlock) {
			return(fplNetworkResult_Timeout);
		}
		return(receiveResult);
	}
	// The receive timeout of zero means no limit, the smallest wait is one millisecond
	const uint32_t minTimeout = 1;
	uint32_t receiveTimeout = fplMax(timeout, minTimeout);
	fplNetworkSocketSetOption(&state->networkSocket, fplNetworkSocketOption_ReceiveTimeout, (int32_t)receiveTimeout);
	fplNetworkResult receiveResult = fplNetworkSocketReceive(&state->networkSocket, buffer, maxBufferSize, fplNetworkReceiveFlags_None, outReceivedSize);
	return(receiveResult);
}

// Prints everything that arrives until the time is up, the connection ends or --expect has been found; false when the connection is gone
static bool ClientReceiveFor(ClientState *state, const uint32_t milliseconds, const bool untilSilence) {
	static uint8_t buffer[CLIENT_RECEIVE_BUFFER_SIZE];
	fplTimestamp startTime = fplTimestampQuery();
	for (;;) {
		uint32_t remaining = milliseconds;
		if (!untilSilence) {
			fplTimestamp now = fplTimestampQuery();
			double elapsedSeconds = fplTimestampElapsed(startTime, now);
			const double millisecondsPerSecond = 1000.0;
			double elapsedMilliseconds = elapsedSeconds * millisecondsPerSecond;
			if (elapsedMilliseconds >= (double)milliseconds) {
				return(true);
			}
			remaining = milliseconds - (uint32_t)elapsedMilliseconds;
		}
		size_t receivedSize = 0;
		fplNetworkResult receiveResult = ClientReceiveOnce(state, buffer, sizeof(buffer), remaining, &receivedSize);
		if (receiveResult == fplNetworkResult_Timeout) {
			if (untilSilence && state->options.verbose) {
				fplConsoleFormatOut("No more answers within %u ms\n", (unsigned)milliseconds);
			}
			return(true);
		}
		if (receiveResult == fplNetworkResult_Closed) {
			fplConsoleOut("The host has closed the connection\n");
			return(false);
		}
		if (receiveResult == fplNetworkResult_MessageTruncated) {
			fplConsoleOut("The datagram was larger than the buffer, its rest is lost\n");
		} else if (receiveResult != fplNetworkResult_Success) {
			ClientPrintResult("Receiving", receiveResult);
			return(false);
		}
		ClientPrintData("Received", buffer, receivedSize);
		ClientRemember(state, buffer, receivedSize);
		if (state->expectFound) {
			return(true);
		}
	}
}

static int ClientRunConnect(ClientState *state) {
	const ClientOptions *options = &state->options;
	bool connected = ClientConnect(state);
	if (!connected) {
		return(clientExitCodeFailure);
	}
	bool isOpen = true;
	if (options->sendText != fpl_null) {
		static char sendBuffer[CLIENT_SEND_BUFFER_SIZE];
		size_t sendLength = ClientUnescape(options->sendText, sendBuffer, sizeof(sendBuffer));
		for (uint32_t repeatIndex = 0; repeatIndex < options->repeatCount && isOpen; ++repeatIndex) {
			fplNetworkResult sendResult = ClientSendAll(state, sendBuffer, sendLength);
			if (sendResult != fplNetworkResult_Success) {
				ClientPrintResult("Sending", sendResult);
				isOpen = false;
				break;
			}
			// The pause between two sends already prints the answers
			bool isLast = (repeatIndex + 1) == options->repeatCount;
			if (!isLast && options->intervalInMilliseconds > 0) {
				isOpen = ClientReceiveFor(state, options->intervalInMilliseconds, false);
			}
		}
	}
	if (isOpen && !state->expectFound) {
		ClientReceiveFor(state, options->receiveTimeout, true);
	}
	fplNetworkSocketClose(&state->networkSocket);
	if (options->expectText != fpl_null) {
		if (!state->expectFound) {
			fplConsoleFormatError("The answers do not contain '%s'\n", options->expectText);
			return(clientExitCodeFailure);
		}
		fplConsoleFormatOut("Found '%s'\n", options->expectText);
	}
	return(0);
}

//
// Broadcast
//
static int ClientRunBroadcast(ClientState *state) {
	const ClientOptions *options = &state->options;
	fplNetworkEndpoint target = fplZeroInit;
	const size_t wholeTextLength = 0;
	bool isEndpoint = fplNetworkParseEndpoint(options->target, wholeTextLength, &target);
	if (!isEndpoint) {
		uint32_t port = 0;
		const uint32_t minPort = 1;
		bool isPort = ClientParseNumber(options->target, minPort, UINT16_MAX, &port);
		if (!isPort) {
			fplConsoleFormatError("'%s' is neither a port nor an IPv4 endpoint\n", options->target);
			return(clientExitCodeArguments);
		}
		fplNetworkAddressIPv4 broadcastAddress = fplNetworkMakeAddressIPv4Broadcast();
		target = fplNetworkMakeEndpointIPv4(broadcastAddress, (uint16_t)port);
	}
	if (target.family != fplNetworkAddressFamily_IPv4) {
		fplConsoleError("Broadcasts exist for IPv4 only\n");
		return(clientExitCodeArguments);
	}
	fplNetworkResult createResult = fplNetworkSocketCreate(fplNetworkAddressFamily_IPv4, fplNetworkSocketType_Datagram, fplNetworkSocketFlags_None, &state->networkSocket);
	if (createResult != fplNetworkResult_Success) {
		ClientPrintResult("Creating the socket", createResult);
		return(clientExitCodeFailure);
	}
	// Without the option the system refuses to send to a broadcast address
	const int32_t enabled = 1;
	fplNetworkResult optionResult = fplNetworkSocketSetOption(&state->networkSocket, fplNetworkSocketOption_Broadcast, enabled);
	if (optionResult != fplNetworkResult_Success) {
		ClientPrintResult("Allowing broadcasts", optionResult);
		fplNetworkSocketClose(&state->networkSocket);
		return(clientExitCodeFailure);
	}
	static char sendBuffer[CLIENT_SEND_BUFFER_SIZE];
	size_t sendLength = ClientUnescape(options->sendText, sendBuffer, sizeof(sendBuffer));
	size_t sentSize = 0;
	fplNetworkResult sendResult = fplNetworkSocketSendTo(&state->networkSocket, sendBuffer, sendLength, &target, &sentSize);
	char targetText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
	fplNetworkFormatEndpoint(&target, targetText, sizeof(targetText));
	if (sendResult != fplNetworkResult_Success) {
		ClientPrintResult("Sending the broadcast", sendResult);
		fplNetworkSocketClose(&state->networkSocket);
		return(clientExitCodeFailure);
	}
	fplConsoleFormatOut("Sent %zu bytes to %s, waiting %u ms for answers\n", sentSize, targetText, (unsigned)options->receiveTimeout);

	// Every host may answer, each answer names its sender
	static uint8_t buffer[CLIENT_RECEIVE_BUFFER_SIZE];
	const uint32_t minTimeout = 1;
	uint32_t receiveTimeout = fplMax(options->receiveTimeout, minTimeout);
	fplNetworkSocketSetOption(&state->networkSocket, fplNetworkSocketOption_ReceiveTimeout, (int32_t)receiveTimeout);
	uint32_t answerCount = 0;
	for (;;) {
		fplNetworkEndpoint senderEndpoint = fplZeroInit;
		size_t receivedSize = 0;
		fplNetworkResult receiveResult = fplNetworkSocketReceiveFrom(&state->networkSocket, buffer, sizeof(buffer), fplNetworkReceiveFlags_None, &senderEndpoint, &receivedSize);
		if (receiveResult != fplNetworkResult_Success && receiveResult != fplNetworkResult_MessageTruncated) {
			break;
		}
		++answerCount;
		char senderText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
		fplNetworkFormatEndpoint(&senderEndpoint, senderText, sizeof(senderText));
		char prefix[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH * 2];
		fplStringFormat(prefix, sizeof(prefix), "Answer from %s,", senderText);
		ClientPrintData(prefix, buffer, receivedSize);
		ClientRemember(state, buffer, receivedSize);
	}
	fplConsoleFormatOut("%u answers\n", (unsigned)answerCount);
	fplNetworkSocketClose(&state->networkSocket);
	if (options->expectText != fpl_null && !state->expectFound) {
		fplConsoleFormatError("The answers do not contain '%s'\n", options->expectText);
		return(clientExitCodeFailure);
	}
	return(0);
}

//
// Resolve and ping
//
static int ClientRunResolve(ClientState *state) {
	const ClientOptions *options = &state->options;
	fplNetworkResolveHints hints = fplZeroInit;
	hints.family = options->family;
	fplNetworkEndpoint endpoints[CLIENT_MAX_ENDPOINT_COUNT];
	size_t foundCount = 0;
	const uint16_t noPort = 0;
	fplNetworkResult resolveResult = fplNetworkResolve(options->target, noPort, &hints, endpoints, CLIENT_MAX_ENDPOINT_COUNT, &foundCount);
	if (resolveResult != fplNetworkResult_Success) {
		ClientPrintResult("Resolving", resolveResult);
		return(clientExitCodeFailure);
	}
	size_t shownCount = fplMin(foundCount, (size_t)CLIENT_MAX_ENDPOINT_COUNT);
	fplConsoleFormatOut("'%s' has %zu addresses:\n", options->target, foundCount);
	for (size_t endpointIndex = 0; endpointIndex < shownCount; ++endpointIndex) {
		const fplNetworkEndpoint *endpoint = &endpoints[endpointIndex];
		char addressText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
		if (endpoint->family == fplNetworkAddressFamily_IPv6) {
			fplNetworkFormatAddressIPv6(&endpoint->ipv6, addressText, sizeof(addressText));
		} else {
			fplNetworkFormatAddressIPv4(&endpoint->ipv4, addressText, sizeof(addressText));
		}
		const char *familyName = (endpoint->family == fplNetworkAddressFamily_IPv6) ? "IPv6" : "IPv4";
		fplConsoleFormatOut("  %s %s\n", familyName, addressText);
	}
	return(0);
}

static int ClientRunPing(ClientState *state) {
	const ClientOptions *options = &state->options;
	const double microsecondsPerMillisecond = 1000.0;
	const uint16_t noPort = 0;
	fplNetworkEndpoint endpoints[CLIENT_MAX_ENDPOINT_COUNT];
	size_t foundCount = 0;
	fplNetworkResolveHints hints = fplZeroInit;
	hints.family = options->family;
	fplNetworkResult resolveResult = fplNetworkResolve(options->target, noPort, &hints, endpoints, CLIENT_MAX_ENDPOINT_COUNT, &foundCount);
	if (resolveResult != fplNetworkResult_Success) {
		ClientPrintResult("Resolving", resolveResult);
		return(clientExitCodeFailure);
	}
	const fplNetworkEndpoint *target = &endpoints[0];
	char targetText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
	if (target->family == fplNetworkAddressFamily_IPv6) {
		fplNetworkFormatAddressIPv6(&target->ipv6, targetText, sizeof(targetText));
	} else {
		fplNetworkFormatAddressIPv4(&target->ipv4, targetText, sizeof(targetText));
	}
	fplConsoleFormatOut("Pinging %s (%s)\n", options->target, targetText);
	uint32_t replyCount = 0;
	double totalMilliseconds = 0.0;
	for (uint32_t pingIndex = 0; pingIndex < options->pingCount; ++pingIndex) {
		if (pingIndex > 0) {
			fplThreadSleep(clientPingIntervalInMilliseconds);
		}
		fplNetworkPingResult pingResult = fplZeroInit;
		fplNetworkResult result = fplNetworkPing(target, options->pingPayloadSize, clientPingTimeout, &pingResult);
		if (result == fplNetworkResult_AccessDenied) {
			fplConsoleError("The system does not allow ICMP for this user (Linux: net.ipv4.ping_group_range)\n");
			return(clientExitCodeFailure);
		}
		if (result != fplNetworkResult_Success) {
			const char *resultName = fplNetworkGetResultName(result);
			fplConsoleFormatOut("No reply: %s\n", resultName);
			continue;
		}
		++replyCount;
		double milliseconds = (double)pingResult.roundTripMicroseconds / microsecondsPerMillisecond;
		totalMilliseconds += milliseconds;
		char responderText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
		if (pingResult.responder.family == fplNetworkAddressFamily_IPv6) {
			fplNetworkFormatAddressIPv6(&pingResult.responder.ipv6, responderText, sizeof(responderText));
		} else {
			fplNetworkFormatAddressIPv4(&pingResult.responder.ipv4, responderText, sizeof(responderText));
		}
		if (pingResult.timeToLive > 0) {
			fplConsoleFormatOut("Reply from %s: bytes=%u time=%.3f ms ttl=%u\n", responderText, (unsigned)pingResult.replyPayloadSize, milliseconds, (unsigned)pingResult.timeToLive);
		} else {
			fplConsoleFormatOut("Reply from %s: bytes=%u time=%.3f ms\n", responderText, (unsigned)pingResult.replyPayloadSize, milliseconds);
		}
	}
	double averageMilliseconds = (replyCount > 0) ? (totalMilliseconds / (double)replyCount) : 0.0;
	fplConsoleFormatOut("%u of %u replies, average %.3f ms\n", (unsigned)replyCount, (unsigned)options->pingCount, averageMilliseconds);
	int exitCode = (replyCount > 0) ? 0 : clientExitCodeFailure;
	return(exitCode);
}

//
// QMP
//

// Skips a JSON string that starts at the quote, returns the index behind the closing quote
static size_t ClientJsonSkipString(const char *text, const size_t textLength, size_t index) {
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

static size_t ClientJsonSkipWhitespace(const char *text, const size_t textLength, size_t index) {
	while (index < textLength && (text[index] == ' ' || text[index] == '\t' || text[index] == '\r' || text[index] == '\n')) {
		++index;
	}
	return(index);
}

// Skips one JSON value of any kind, returns the index behind it
static size_t ClientJsonSkipValue(const char *text, const size_t textLength, size_t index) {
	if (index >= textLength) {
		return(index);
	}
	char first = text[index];
	if (first == '"') {
		size_t result = ClientJsonSkipString(text, textLength, index);
		return(result);
	}
	if (first == '{' || first == '[') {
		int32_t depth = 0;
		while (index < textLength) {
			char c = text[index];
			if (c == '"') {
				index = ClientJsonSkipString(text, textLength, index);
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

// Whether the outermost JSON object has a key, QMP tells greetings, replies and events apart by it
static bool ClientJsonHasKey(const char *objectText, const size_t objectLength, const char *key) {
	size_t keyLength = fplGetStringLength(key);
	size_t index = ClientJsonSkipWhitespace(objectText, objectLength, 0);
	if (index >= objectLength || objectText[index] != '{') {
		return(false);
	}
	++index;
	while (index < objectLength) {
		index = ClientJsonSkipWhitespace(objectText, objectLength, index);
		if (index >= objectLength || objectText[index] != '"') {
			return(false);
		}
		size_t keyStart = index + 1;
		index = ClientJsonSkipString(objectText, objectLength, index);
		size_t foundKeyLength = index - keyStart - 1;
		if (foundKeyLength == keyLength) {
			bool isKeyEqual = fplIsStringEqualLen(objectText + keyStart, foundKeyLength, key, keyLength);
			if (isKeyEqual) {
				return(true);
			}
		}
		index = ClientJsonSkipWhitespace(objectText, objectLength, index);
		if (index >= objectLength || objectText[index] != ':') {
			return(false);
		}
		++index;
		index = ClientJsonSkipWhitespace(objectText, objectLength, index);
		index = ClientJsonSkipValue(objectText, objectLength, index);
		index = ClientJsonSkipWhitespace(objectText, objectLength, index);
		if (index < objectLength && objectText[index] == ',') {
			++index;
		} else {
			return(false);
		}
	}
	return(false);
}

// Feeds received bytes into the JSON object splitter, QMP has no other framing; returns true when an object is complete and the bytes it did not use
static bool ClientQmpFeed(ClientState *state, const uint8_t *data, const size_t dataSize, size_t *outUsedSize) {
	for (size_t byteIndex = 0; byteIndex < dataSize; ++byteIndex) {
		char c = (char)data[byteIndex];
		if (state->qmpDepth == 0 && c != '{') {
			continue;
		}
		if (state->qmpObjectLength + 1 >= sizeof(state->qmpObject)) {
			// An object this large is no QMP message, it is dropped
			state->qmpObjectLength = 0;
			state->qmpDepth = 0;
			state->qmpInString = false;
			state->qmpEscaped = false;
			continue;
		}
		state->qmpObject[state->qmpObjectLength++] = c;
		if (state->qmpInString) {
			if (state->qmpEscaped) {
				state->qmpEscaped = false;
			} else if (c == '\\') {
				state->qmpEscaped = true;
			} else if (c == '"') {
				state->qmpInString = false;
			}
			continue;
		}
		if (c == '"') {
			state->qmpInString = true;
		} else if (c == '{' || c == '[') {
			++state->qmpDepth;
		} else if (c == '}' || c == ']') {
			--state->qmpDepth;
			if (state->qmpDepth == 0) {
				state->qmpObject[state->qmpObjectLength] = 0;
				*outUsedSize = byteIndex + 1;
				return(true);
			}
		}
	}
	*outUsedSize = dataSize;
	return(false);
}

// Receives the next complete QMP object, bytes after it stay for the next call
static fplNetworkResult ClientQmpReadObject(ClientState *state, uint8_t *pending, size_t *pendingSize, const uint32_t timeout) {
	state->qmpObjectLength = 0;
	for (;;) {
		if (*pendingSize > 0) {
			size_t usedSize = 0;
			bool isComplete = ClientQmpFeed(state, pending, *pendingSize, &usedSize);
			size_t restSize = *pendingSize - usedSize;
			ClientMoveToFront(pending, usedSize, restSize);
			*pendingSize = restSize;
			if (isComplete) {
				return(fplNetworkResult_Success);
			}
		}
		size_t receivedSize = 0;
		fplNetworkResult receiveResult = ClientReceiveOnce(state, pending, CLIENT_RECEIVE_BUFFER_SIZE, timeout, &receivedSize);
		if (receiveResult != fplNetworkResult_Success) {
			return(receiveResult);
		}
		if (state->options.verbose) {
			fplConsoleFormatOut("Received %zu bytes\n", receivedSize);
		}
		*pendingSize = receivedSize;
	}
}

// Reads objects until the reply of a command, events in between are printed
static fplNetworkResult ClientQmpReadReply(ClientState *state, uint8_t *pending, size_t *pendingSize, bool *outIsError) {
	for (;;) {
		fplNetworkResult readResult = ClientQmpReadObject(state, pending, pendingSize, state->options.receiveTimeout);
		if (readResult != fplNetworkResult_Success) {
			return(readResult);
		}
		bool isEvent = ClientJsonHasKey(state->qmpObject, state->qmpObjectLength, "event");
		if (isEvent) {
			fplConsoleFormatOut("Event: %s\n", state->qmpObject);
			continue;
		}
		bool isReturn = ClientJsonHasKey(state->qmpObject, state->qmpObjectLength, "return");
		bool isError = ClientJsonHasKey(state->qmpObject, state->qmpObjectLength, "error");
		if (isReturn || isError) {
			*outIsError = isError;
			return(fplNetworkResult_Success);
		}
		fplConsoleFormatOut("Unexpected: %s\n", state->qmpObject);
	}
}

static int ClientRunQmp(ClientState *state) {
	const ClientOptions *options = &state->options;
	static uint8_t pending[CLIENT_RECEIVE_BUFFER_SIZE];
	size_t pendingSize = 0;
	bool connected = ClientConnect(state);
	if (!connected) {
		return(clientExitCodeFailure);
	}
	int exitCode = clientExitCodeFailure;

	// The server talks first
	fplNetworkResult greetingResult = ClientQmpReadObject(state, pending, &pendingSize, options->receiveTimeout);
	bool isGreeting = (greetingResult == fplNetworkResult_Success) && ClientJsonHasKey(state->qmpObject, state->qmpObjectLength, "QMP");
	if (!isGreeting) {
		const char *resultName = fplNetworkGetResultName(greetingResult);
		fplConsoleFormatError("No QMP greeting: %s\n", resultName);
		fplNetworkSocketClose(&state->networkSocket);
		return(clientExitCodeFailure);
	}
	fplConsoleFormatOut("Greeting: %s\n", state->qmpObject);

	// Nothing but qmp_capabilities is accepted before the negotiation
	const char *capabilitiesCommand = "{\"execute\": \"qmp_capabilities\"}\n";
	size_t capabilitiesLength = fplGetStringLength(capabilitiesCommand);
	fplNetworkResult sendResult = ClientSendAll(state, capabilitiesCommand, capabilitiesLength);
	bool isError = false;
	fplNetworkResult replyResult = fplNetworkResult_Unknown;
	if (sendResult == fplNetworkResult_Success) {
		replyResult = ClientQmpReadReply(state, pending, &pendingSize, &isError);
	}
	if (sendResult != fplNetworkResult_Success || replyResult != fplNetworkResult_Success || isError) {
		fplConsoleError("The capabilities negotiation failed\n");
		fplNetworkSocketClose(&state->networkSocket);
		return(clientExitCodeFailure);
	}
	fplConsoleFormatOut("Capabilities: %s\n", state->qmpObject);

	char command[CLIENT_QMP_COMMAND_MAX_LENGTH];
	size_t commandLength;
	if (options->qmpArguments != fpl_null) {
		commandLength = fplStringFormat(command, sizeof(command), "{\"execute\": \"%s\", \"arguments\": %s}\n", options->qmpCommand, options->qmpArguments);
	} else {
		commandLength = fplStringFormat(command, sizeof(command), "{\"execute\": \"%s\"}\n", options->qmpCommand);
	}
	fplConsoleFormatOut("Command: %s", command);
	sendResult = ClientSendAll(state, command, commandLength);
	if (sendResult != fplNetworkResult_Success) {
		ClientPrintResult("Sending the command", sendResult);
		fplNetworkSocketClose(&state->networkSocket);
		return(clientExitCodeFailure);
	}
	replyResult = ClientQmpReadReply(state, pending, &pendingSize, &isError);
	bool isQuit = fplIsStringEqual(options->qmpCommand, "quit");
	if (replyResult == fplNetworkResult_Success) {
		fplConsoleFormatOut("Reply: %s\n", state->qmpObject);
		ClientRemember(state, (const uint8_t *)state->qmpObject, state->qmpObjectLength);
		exitCode = isError ? clientExitCodeFailure : 0;
	} else if (isQuit && (replyResult == fplNetworkResult_Closed || replyResult == fplNetworkResult_ConnectionReset)) {
		// QEMU often ends the connection right after quit, before the reply has gone out
		fplConsoleOut("The connection ended after quit, as QEMU does\n");
		exitCode = 0;
	} else {
		ClientPrintResult("Waiting for the reply", replyResult);
	}

	// Events that arrive after the reply
	if (exitCode == 0 && options->qmpListenSeconds > 0) {
		const uint32_t millisecondsPerSecond = 1000;
		fplTimestamp listenStart = fplTimestampQuery();
		uint32_t listenMilliseconds = options->qmpListenSeconds * millisecondsPerSecond;
		for (;;) {
			fplTimestamp now = fplTimestampQuery();
			double elapsedSeconds = fplTimestampElapsed(listenStart, now);
			if (elapsedSeconds >= (double)options->qmpListenSeconds) {
				break;
			}
			uint32_t remaining = listenMilliseconds - (uint32_t)(elapsedSeconds * (double)millisecondsPerSecond);
			fplNetworkResult readResult = ClientQmpReadObject(state, pending, &pendingSize, remaining);
			if (readResult != fplNetworkResult_Success) {
				if (readResult != fplNetworkResult_Timeout) {
					const char *resultName = fplNetworkGetResultName(readResult);
					fplConsoleFormatOut("The connection ended: %s\n", resultName);
				}
				break;
			}
			fplConsoleFormatOut("Event: %s\n", state->qmpObject);
		}
	}
	fplNetworkSocketClose(&state->networkSocket);
	if (exitCode == 0 && options->expectText != fpl_null) {
		if (!state->expectFound) {
			fplConsoleFormatError("The reply does not contain '%s'\n", options->expectText);
			return(clientExitCodeFailure);
		}
		fplConsoleFormatOut("Found '%s'\n", options->expectText);
	}
	return(exitCode);
}

int main(int argc, char **argv) {
	static ClientState state;
	bool showHelp = false;
	bool parsed = ClientParseArguments(argc, argv, &state.options, &showHelp);
	if (!parsed) {
		ClientPrintUsage();
		return(clientExitCodeArguments);
	}
	if (showHelp) {
		ClientPrintUsage();
		return(0);
	}
	if (!fplPlatformInit(fplInitFlags_Console | fplInitFlags_Network, fpl_null)) {
		const char *lastError = fplGetLastError();
		fplConsoleFormatError("Platform initialization failed: %s\n", lastError);
		return(clientExitCodeFailure);
	}
	int exitCode;
	switch (state.options.action) {
		case ClientAction_Broadcast:
			exitCode = ClientRunBroadcast(&state);
			break;
		case ClientAction_Resolve:
			exitCode = ClientRunResolve(&state);
			break;
		case ClientAction_Ping:
			exitCode = ClientRunPing(&state);
			break;
		case ClientAction_Qmp:
			exitCode = ClientRunQmp(&state);
			break;
		default:
			exitCode = ClientRunConnect(&state);
			break;
	}
	fplPlatformRelease();
	return(exitCode);
}
