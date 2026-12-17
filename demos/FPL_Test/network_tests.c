/*
-------------------------------------------------------------------------------
Name:
	FPL-Demo | Network Tests

Description:
	Tests for the fplNetwork* API.

	The pure helpers (byte order, addresses and endpoints) run without any
	initialization. The socket tests use the loopback interface only: a ping of
	127.0.0.1, a non-blocking echo over TCP, UDP and a local socket, a receive
	timeout, a refused connection and a missing socket file.

	Everything runs in one thread, the sockets are non-blocking and are waited
	for with fplNetworkPoll(). A family the system does not support (no IPv6
	stack, local sockets before Windows 10 version 1803) and a ping the system
	does not allow are skipped and reported.

License:
	Copyright (c) 2017-2026 Torsten Spaete
	MIT License (See LICENSE file)
-------------------------------------------------------------------------------
*/

/* This translation unit consumes the FPL public API only.
 * fpl_test.c owns FPL_IMPLEMENTATION; do NOT define it here. */
#include <final_platform_layer.h>

// Milliseconds a poll waits on the loopback interface, far more than a loopback round trip ever takes
static const fplTimeoutValue networkTestLoopbackTimeout = 5000;
// Milliseconds the ping of 127.0.0.1 waits for its reply
static const fplTimeoutValue networkTestPingTimeout = 1000;
// Number of payload bytes of a ping with the default payload
static const uint32_t networkTestPingDefaultPayloadSize = 32;
// Milliseconds of the receive timeout test
static const int32_t networkTestReceiveTimeoutInMilliseconds = 100;
// Lowest number of seconds the receive timeout may take, a bit below the timeout for the timer granularity
static const double networkTestReceiveTimeoutMinSeconds = 0.09;
// Highest number of seconds the receive timeout may take, generous for a loaded machine
static const double networkTestReceiveTimeoutMaxSeconds = 2.0;
// Text the client sends to the server
static const char *networkTestRequestText = "ping";
// Text the server answers with
static const char *networkTestReplyText = "pong";
// Number of characters of the receive buffers
#define NETWORK_TEST_BUFFER_SIZE 64
// Port zero lets the system choose a free port when binding
static const uint16_t networkTestAnyPort = 0;
// Scope id of every address that is not link-local
static const uint32_t networkTestNoScopeId = 0;
// Backlog zero is the default backlog of the system
static const uint32_t networkTestDefaultBacklog = 0;
// Payload size zero asks for the default payload of the ping
static const uint32_t networkTestPingDefaultPayloadRequest = 0;
// Text length zero computes the length of a null-terminated text
static const size_t networkTestWholeTextLen = 0;

// Checks a network result and names both results when they differ
static void NetworkTestsAssertResult(const fplNetworkResult expectedResult, const fplNetworkResult actualResult) {
	if (expectedResult != actualResult) {
		const char *expectedName = fplNetworkGetResultName(expectedResult);
		const char *actualName = fplNetworkGetResultName(actualResult);
		int32_t nativeError = fplNetworkGetLastNativeError();
		ftFail("expected network result '%s', got '%s' (native error %d)", expectedName, actualName, (int)nativeError);
	}
	ftAssert(expectedResult == actualResult);
}

// Makes the loopback endpoint of an IP family
static fplNetworkEndpoint NetworkTestsMakeLoopbackEndpoint(const fplNetworkAddressFamily family, const uint16_t port) {
	fplNetworkEndpoint result;
	if (family == fplNetworkAddressFamily_IPv6) {
		fplNetworkAddressIPv6 loopbackAddress = fplNetworkMakeAddressIPv6Loopback();
		result = fplNetworkMakeEndpointIPv6(loopbackAddress, port, networkTestNoScopeId);
	} else {
		fplNetworkAddressIPv4 loopbackAddress = fplNetworkMakeAddressIPv4Loopback();
		result = fplNetworkMakeEndpointIPv4(loopbackAddress, port);
	}
	return(result);
}

// Waits until a socket is ready for the requested flags and returns the flags that occurred
static fplNetworkPollFlags NetworkTestsWaitFor(const fplNetworkSocket *networkSocket, const fplNetworkPollFlags requestedFlags) {
	fplNetworkPollEntry entry = fplZeroInit;
	entry.networkSocket = networkSocket;
	entry.requestedFlags = requestedFlags;
	size_t readyCount = 0;
	fplNetworkResult pollResult = fplNetworkPoll(&entry, 1, networkTestLoopbackTimeout, &readyCount);
	NetworkTestsAssertResult(fplNetworkResult_Success, pollResult);
	ftAssertSizeEquals(1, readyCount);
	return(entry.returnedFlags);
}

// Waits for data on a non-blocking stream socket and checks that it is the expected text
static void NetworkTestsReceiveText(const fplNetworkSocket *networkSocket, const char *expectedText) {
	fplNetworkPollFlags returnedFlags = NetworkTestsWaitFor(networkSocket, fplNetworkPollFlags_Read);
	ftAssertTrue((returnedFlags & fplNetworkPollFlags_Read) == fplNetworkPollFlags_Read);
	char buffer[NETWORK_TEST_BUFFER_SIZE] = fplZeroInit;
	size_t receivedSize = 0;
	fplNetworkResult receiveResult = fplNetworkSocketReceive(networkSocket, buffer, sizeof(buffer) - 1, fplNetworkReceiveFlags_None, &receivedSize);
	NetworkTestsAssertResult(fplNetworkResult_Success, receiveResult);
	size_t expectedSize = fplGetStringLength(expectedText);
	ftAssertSizeEquals(expectedSize, receivedSize);
	ftAssertStringEquals(expectedText, buffer);
}

// Sends a text completely, a few bytes always fit into the send buffer of a fresh connection
static void NetworkTestsSendText(const fplNetworkSocket *networkSocket, const char *text) {
	size_t textSize = fplGetStringLength(text);
	size_t sentSize = 0;
	fplNetworkResult sendResult = fplNetworkSocketSend(networkSocket, text, textSize, &sentSize);
	NetworkTestsAssertResult(fplNetworkResult_Success, sendResult);
	ftAssertSizeEquals(textSize, sentSize);
}

//
// Pure helpers, no initialization required
//
static void NetworkTestsByteOrder(void) {
	ftMsg("Test Network byte order\n");
	const uint16_t hostValue16 = 0x1234;
	const uint32_t hostValue32 = 0x01020304;
	const uint64_t hostValue64 = 0x0102030405060708ULL;
	const uint8_t expectedBytes[] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08 };
	const uint8_t expectedBytes16[] = { 0x12, 0x34 };

	uint16_t networkValue16 = fplNetworkHostToNetU16(hostValue16);
	uint32_t networkValue32 = fplNetworkHostToNetU32(hostValue32);
	uint64_t networkValue64 = fplNetworkHostToNetU64(hostValue64);

	// The network byte order is big-endian on every platform
	uint8_t bytes16[sizeof(networkValue16)];
	uint8_t bytes32[sizeof(networkValue32)];
	uint8_t bytes64[sizeof(networkValue64)];
	fplMemoryCopy(&networkValue16, sizeof(networkValue16), bytes16);
	fplMemoryCopy(&networkValue32, sizeof(networkValue32), bytes32);
	fplMemoryCopy(&networkValue64, sizeof(networkValue64), bytes64);
	for (size_t byteIndex = 0; byteIndex < sizeof(bytes16); ++byteIndex) {
		ftAssertU8Equals(expectedBytes16[byteIndex], bytes16[byteIndex]);
	}
	for (size_t byteIndex = 0; byteIndex < sizeof(bytes32); ++byteIndex) {
		ftAssertU8Equals(expectedBytes[byteIndex], bytes32[byteIndex]);
	}
	for (size_t byteIndex = 0; byteIndex < sizeof(bytes64); ++byteIndex) {
		ftAssertU8Equals(expectedBytes[byteIndex], bytes64[byteIndex]);
	}

	uint16_t backValue16 = fplNetworkNetToHostU16(networkValue16);
	uint32_t backValue32 = fplNetworkNetToHostU32(networkValue32);
	uint64_t backValue64 = fplNetworkNetToHostU64(networkValue64);
	ftAssertU16Equals(hostValue16, backValue16);
	ftAssertU32Equals(hostValue32, backValue32);
	ftAssertU64Equals(hostValue64, backValue64);
}

// One parse case: the text, its length (zero for the whole text), whether it is valid and its canonical form
typedef struct NetworkTestsParseCase {
	const char *text;
	size_t textLen;
	bool expectedValid;
	const char *expectedFormat;
} NetworkTestsParseCase;

static const NetworkTestsParseCase networkTestIPv4Cases[] = {
	{ "0.0.0.0", 0, true, "0.0.0.0" },
	{ "127.0.0.1", 0, true, "127.0.0.1" },
	{ "255.255.255.255", 0, true, "255.255.255.255" },
	{ "192.168.1.42", 0, true, "192.168.1.42" },
	{ "1.2.3.4xyz", 7, true, "1.2.3.4" },
	{ "", 0, false, fpl_null },
	{ "1.2.3", 0, false, fpl_null },
	{ "1.2.3.4.5", 0, false, fpl_null },
	{ "256.0.0.1", 0, false, fpl_null },
	{ "1.2.3.256", 0, false, fpl_null },
	{ "01.2.3.4", 0, false, fpl_null },
	{ "1..3.4", 0, false, fpl_null },
	{ "1.2.3.", 0, false, fpl_null },
	{ " 1.2.3.4", 0, false, fpl_null },
	{ "1.2.3.4 ", 0, false, fpl_null },
	{ "0x1.2.3.4", 0, false, fpl_null },
	{ "1.2.3.4:80", 0, false, fpl_null },
	{ "4294967296.1.1.1", 0, false, fpl_null },
	{ "1.2.3.4", 5, false, fpl_null },
};

static const NetworkTestsParseCase networkTestIPv6Cases[] = {
	{ "::", 0, true, "::" },
	{ "::1", 0, true, "::1" },
	{ "FE80::1", 0, true, "fe80::1" },
	{ "2001:0db8:0000:0000:0000:ff00:0042:8329", 0, true, "2001:db8::ff00:42:8329" },
	{ "1:2:3:4:5:6:7:8", 0, true, "1:2:3:4:5:6:7:8" },
	{ "1:0:0:2:0:0:0:3", 0, true, "1:0:0:2::3" },
	{ "1:0:0:0:2:0:0:3", 0, true, "1::2:0:0:3" },
	{ "::ffff:192.168.1.42", 0, true, "::ffff:192.168.1.42" },
	{ "::FFFF:c0a8:12a", 0, true, "::ffff:192.168.1.42" },
	{ "::1xyz", 3, true, "::1" },
	{ "", 0, false, fpl_null },
	{ ":", 0, false, fpl_null },
	{ ":::", 0, false, fpl_null },
	{ "1::2::3", 0, false, fpl_null },
	{ "1:2:3:4:5:6:7", 0, false, fpl_null },
	{ "1:2:3:4:5:6:7:8:9", 0, false, fpl_null },
	{ "12345::", 0, false, fpl_null },
	{ "g::", 0, false, fpl_null },
	{ "::1.2.3", 0, false, fpl_null },
	{ "::01.2.3.4", 0, false, fpl_null },
	{ "[::1]", 0, false, fpl_null },
	{ "fe80::1%1", 0, false, fpl_null },
	{ "1.2.3.4", 0, false, fpl_null },
	{ "1:2:3:4:5:6:7:8", 8, false, fpl_null },
};

static const NetworkTestsParseCase networkTestEndpointCases[] = {
	{ "127.0.0.1:4444", 0, true, "127.0.0.1:4444" },
	{ "127.0.0.1", 0, true, "127.0.0.1:0" },
	{ "255.255.255.255:65535", 0, true, "255.255.255.255:65535" },
	{ "[::1]:80", 0, true, "[::1]:80" },
	{ "::1", 0, true, "[::1]:0" },
	{ "[fe80::1%3]:8080", 0, true, "[fe80::1%3]:8080" },
	{ "[::ffff:10.0.0.1]:53", 0, true, "[::ffff:10.0.0.1]:53" },
	{ "127.0.0.1:4444xyz", 14, true, "127.0.0.1:4444" },
	{ "", 0, false, fpl_null },
	{ ":80", 0, false, fpl_null },
	{ "127.0.0.1:", 0, false, fpl_null },
	{ "127.0.0.1:65536", 0, false, fpl_null },
	{ "127.0.0.1:080", 0, false, fpl_null },
	{ "localhost:80", 0, false, fpl_null },
	{ "[::1]80", 0, false, fpl_null },
	{ "[::1:80", 0, false, fpl_null },
	{ "[127.0.0.1]:80", 0, false, fpl_null },
	{ "[fe80::1%eth0]:80", 0, false, fpl_null },
	{ "/tmp/qmp.sock", 0, false, fpl_null },
};

static void NetworkTestsAddressesIPv4(void) {
	ftMsg("Test Network IPv4 addresses\n");
	for (size_t caseIndex = 0; caseIndex < fplArrayCount(networkTestIPv4Cases); ++caseIndex) {
		const NetworkTestsParseCase *testCase = &networkTestIPv4Cases[caseIndex];
		fplNetworkAddressIPv4 address = fplZeroInit;
		bool parsed = fplNetworkParseAddressIPv4(testCase->text, testCase->textLen, &address);
		if (parsed != testCase->expectedValid) {
			ftFail("Parsing IPv4 address '%s' gave %s", testCase->text, parsed ? "valid" : "invalid");
		}
		ftAssert(parsed == testCase->expectedValid);
		if (!parsed) {
			continue;
		}
		char formatted[FPL_NETWORK_IPV4_STRING_MAX_LENGTH];
		size_t formattedLen = fplNetworkFormatAddressIPv4(&address, formatted, sizeof(formatted));
		size_t expectedLen = fplGetStringLength(testCase->expectedFormat);
		ftAssertSizeEquals(expectedLen, formattedLen);
		ftAssertStringEquals(testCase->expectedFormat, formatted);
	}

	// The bytes are in the order of the text form
	fplNetworkAddressIPv4 loopbackAddress = fplNetworkMakeAddressIPv4Loopback();
	const uint8_t loopbackFirstNumber = 127;
	const uint8_t loopbackLastNumber = 1;
	fplNetworkAddressIPv4 madeAddress = fplNetworkMakeAddressIPv4(loopbackFirstNumber, 0, 0, loopbackLastNumber);
	ftAssertU8Equals(loopbackFirstNumber, loopbackAddress.bytes[0]);
	ftAssertU8Equals(loopbackLastNumber, loopbackAddress.bytes[3]);
	ftAssertU32Equals(madeAddress.value, loopbackAddress.value);
	const uint32_t expectedLoopbackHostValue = 0x7F000001;
	uint32_t loopbackHostValue = fplNetworkNetToHostU32(loopbackAddress.value);
	ftAssertU32Equals(expectedLoopbackHostValue, loopbackHostValue);
}

static void NetworkTestsAddressesIPv6(void) {
	ftMsg("Test Network IPv6 addresses\n");
	for (size_t caseIndex = 0; caseIndex < fplArrayCount(networkTestIPv6Cases); ++caseIndex) {
		const NetworkTestsParseCase *testCase = &networkTestIPv6Cases[caseIndex];
		fplNetworkAddressIPv6 address = fplZeroInit;
		bool parsed = fplNetworkParseAddressIPv6(testCase->text, testCase->textLen, &address);
		if (parsed != testCase->expectedValid) {
			ftFail("Parsing IPv6 address '%s' gave %s", testCase->text, parsed ? "valid" : "invalid");
		}
		ftAssert(parsed == testCase->expectedValid);
		if (!parsed) {
			continue;
		}
		char formatted[FPL_NETWORK_IPV6_STRING_MAX_LENGTH];
		size_t formattedLen = fplNetworkFormatAddressIPv6(&address, formatted, sizeof(formatted));
		size_t expectedLen = fplGetStringLength(testCase->expectedFormat);
		ftAssertSizeEquals(expectedLen, formattedLen);
		ftAssertStringEquals(testCase->expectedFormat, formatted);
	}

	// IPv4-mapped addresses
	fplNetworkAddressIPv4 address4 = fplNetworkMakeAddressIPv4(192, 168, 1, 42);
	fplNetworkAddressIPv6 mappedAddress = fplNetworkMakeAddressIPv6MappedIPv4(address4);
	fplNetworkAddressIPv4 unmappedAddress = fplZeroInit;
	bool isMapped = fplNetworkTryGetMappedIPv4(&mappedAddress, &unmappedAddress);
	ftAssertTrue(isMapped);
	ftAssertU32Equals(address4.value, unmappedAddress.value);
	fplNetworkAddressIPv6 loopbackAddress = fplNetworkMakeAddressIPv6Loopback();
	bool isLoopbackMapped = fplNetworkTryGetMappedIPv4(&loopbackAddress, &unmappedAddress);
	ftAssertFalse(isLoopbackMapped);
}

static void NetworkTestsEndpoints(void) {
	ftMsg("Test Network endpoints\n");
	for (size_t caseIndex = 0; caseIndex < fplArrayCount(networkTestEndpointCases); ++caseIndex) {
		const NetworkTestsParseCase *testCase = &networkTestEndpointCases[caseIndex];
		fplNetworkEndpoint endpoint = fplZeroInit;
		bool parsed = fplNetworkParseEndpoint(testCase->text, testCase->textLen, &endpoint);
		if (parsed != testCase->expectedValid) {
			ftFail("Parsing endpoint '%s' gave %s", testCase->text, parsed ? "valid" : "invalid");
		}
		ftAssert(parsed == testCase->expectedValid);
		if (!parsed) {
			continue;
		}
		char formatted[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
		size_t formattedLen = fplNetworkFormatEndpoint(&endpoint, formatted, sizeof(formatted));
		size_t expectedLen = fplGetStringLength(testCase->expectedFormat);
		ftAssertSizeEquals(expectedLen, formattedLen);
		ftAssertStringEquals(testCase->expectedFormat, formatted);

		// The canonical form parses back into the same endpoint
		fplNetworkEndpoint roundTripEndpoint = fplZeroInit;
		bool parsedBack = fplNetworkParseEndpoint(formatted, networkTestWholeTextLen, &roundTripEndpoint);
		ftAssertTrue(parsedBack);
		bool isEqual = fplNetworkIsEndpointEqual(&endpoint, &roundTripEndpoint);
		ftAssertTrue(isEqual);
	}

	// Equality compares the port and keeps IPv4 apart from its IPv4-mapped form
	const uint16_t port = 4444;
	const uint16_t otherPort = 4445;
	fplNetworkAddressIPv4 loopbackAddress4 = fplNetworkMakeAddressIPv4Loopback();
	fplNetworkAddressIPv6 mappedAddress = fplNetworkMakeAddressIPv6MappedIPv4(loopbackAddress4);
	fplNetworkEndpoint endpoint4 = fplNetworkMakeEndpointIPv4(loopbackAddress4, port);
	fplNetworkEndpoint otherPortEndpoint4 = fplNetworkMakeEndpointIPv4(loopbackAddress4, otherPort);
	fplNetworkEndpoint mappedEndpoint = fplNetworkMakeEndpointIPv6(mappedAddress, port, networkTestNoScopeId);
	bool isSamePortEqual = fplNetworkIsEndpointEqual(&endpoint4, &endpoint4);
	bool isOtherPortEqual = fplNetworkIsEndpointEqual(&endpoint4, &otherPortEndpoint4);
	bool isMappedEqual = fplNetworkIsEndpointEqual(&endpoint4, &mappedEndpoint);
	ftAssertTrue(isSamePortEqual);
	ftAssertFalse(isOtherPortEqual);
	ftAssertFalse(isMappedEqual);

	// Local endpoints carry the path as text
	const char *localPath = "/tmp/qmp.sock";
	fplNetworkEndpoint localEndpoint = fplZeroInit;
	bool madeLocal = fplNetworkMakeEndpointLocal(localPath, &localEndpoint);
	ftAssertTrue(madeLocal);
	ftAssertS32Equals((int32_t)fplNetworkAddressFamily_Local, (int32_t)localEndpoint.family);
	char localText[FPL_NETWORK_ENDPOINT_STRING_MAX_LENGTH];
	fplNetworkFormatEndpoint(&localEndpoint, localText, sizeof(localText));
	ftAssertStringEquals(localPath, localText);
}

static void NetworkTestsOutputBuffers(void) {
	ftMsg("Test Network output buffers (the logged errors are expected)\n");
	const char *expectedText = "192.168.100.200";
	fplNetworkAddressIPv4 address = fplNetworkMakeAddressIPv4(192, 168, 100, 200);
	size_t expectedLen = fplGetStringLength(expectedText);

	// A query with fpl_null returns the length without the null-terminator
	const size_t queryBufferLen = 0;
	size_t requiredLen = fplNetworkFormatAddressIPv4(&address, fpl_null, queryBufferLen);
	ftAssertSizeEquals(expectedLen, requiredLen);

	// A buffer of exactly that length plus the null-terminator is enough
	char exactBuffer[FPL_NETWORK_IPV4_STRING_MAX_LENGTH];
	size_t exactLen = fplNetworkFormatAddressIPv4(&address, exactBuffer, requiredLen + 1);
	ftAssertSizeEquals(expectedLen, exactLen);
	ftAssertStringEquals(expectedText, exactBuffer);

	// A buffer one character too small returns zero and is an argument error
	size_t errorCountBefore = fplGetErrorCount();
	char smallBuffer[FPL_NETWORK_IPV4_STRING_MAX_LENGTH] = "untouched";
	size_t smallLen = fplNetworkFormatAddressIPv4(&address, smallBuffer, requiredLen);
	size_t errorCountAfter = fplGetErrorCount();
	ftAssertSizeEquals(0, smallLen);
	ftAssertStringEquals("untouched", smallBuffer);
	ftAssertSizeEquals(errorCountBefore + 1, errorCountAfter);

	// Null references are argument errors, invalid text is not
	fplNetworkEndpoint endpoint = fplZeroInit;
	errorCountBefore = fplGetErrorCount();
	bool parsedNullText = fplNetworkParseEndpoint(fpl_null, networkTestWholeTextLen, &endpoint);
	bool parsedNullTarget = fplNetworkParseEndpoint("127.0.0.1:80", networkTestWholeTextLen, fpl_null);
	bool parsedInvalidText = fplNetworkParseEndpoint("invalid", networkTestWholeTextLen, &endpoint);
	errorCountAfter = fplGetErrorCount();
	ftAssertFalse(parsedNullText);
	ftAssertFalse(parsedNullTarget);
	ftAssertFalse(parsedInvalidText);
	const size_t expectedArgumentErrorCount = 2;
	ftAssertSizeEquals(errorCountBefore + expectedArgumentErrorCount, errorCountAfter);
}

//
// Without fplInitFlags_Network
//
static void NetworkTestsNotInitialized(void) {
	ftMsg("Test Network without initialization (the logged warnings are expected)\n");
	fplNetworkSocket networkSocket = fplZeroInit;
	fplNetworkResult createResult = fplNetworkSocketCreate(fplNetworkAddressFamily_IPv4, fplNetworkSocketType_Stream, fplNetworkSocketFlags_None, &networkSocket);
	NetworkTestsAssertResult(fplNetworkResult_NotInitialized, createResult);
	ftAssertFalse(networkSocket.isValid);
	size_t endpointCount = 0;
	const size_t countOnlyMaxEndpointCount = 0;
	fplNetworkResult resolveResult = fplNetworkResolve("localhost", networkTestAnyPort, fpl_null, fpl_null, countOnlyMaxEndpointCount, &endpointCount);
	NetworkTestsAssertResult(fplNetworkResult_NotInitialized, resolveResult);
	fplNetworkEndpoint target = NetworkTestsMakeLoopbackEndpoint(fplNetworkAddressFamily_IPv4, networkTestAnyPort);
	fplNetworkResult pingResult = fplNetworkPing(&target, networkTestPingDefaultPayloadRequest, networkTestPingTimeout, fpl_null);
	NetworkTestsAssertResult(fplNetworkResult_NotInitialized, pingResult);
}

//
// With fplInitFlags_Network
//
static void NetworkTestsPing(void) {
	ftMsg("Test Network ping 127.0.0.1\n");
	fplNetworkEndpoint target = NetworkTestsMakeLoopbackEndpoint(fplNetworkAddressFamily_IPv4, networkTestAnyPort);
	fplNetworkPingResult pingResult = fplZeroInit;
	fplNetworkResult result = fplNetworkPing(&target, networkTestPingDefaultPayloadRequest, networkTestPingTimeout, &pingResult);
	if (result == fplNetworkResult_AccessDenied || result == fplNetworkResult_NotSupported) {
		const char *resultName = fplNetworkGetResultName(result);
		ftMsg("  skipped: the system does not allow the ping (%s)\n", resultName);
		return;
	}
	NetworkTestsAssertResult(fplNetworkResult_Success, result);
	ftAssertS32Equals((int32_t)fplNetworkAddressFamily_IPv4, (int32_t)pingResult.responder.family);
	ftAssertU32Equals(target.ipv4.value, pingResult.responder.ipv4.value);
	const uint16_t expectedResponderPort = 0;
	ftAssertU16Equals(expectedResponderPort, pingResult.responder.port);
	ftAssertU32Equals(networkTestPingDefaultPayloadSize, pingResult.replyPayloadSize);
	ftMsg("  reply from 127.0.0.1 after %llu us, ttl %u\n", (unsigned long long)pingResult.roundTripMicroseconds, (unsigned)pingResult.timeToLive);
}

static void NetworkTestsResolve(void) {
	ftMsg("Test Network name resolution\n");
	const uint16_t port = 4444;

	// A numeric address never asks a name server
	fplNetworkResolveHints numericHints = fplZeroInit;
	numericHints.flags = fplNetworkResolveFlags_NumericOnly;
	fplNetworkEndpoint endpoints[4];
	size_t endpointCount = 0;
	fplNetworkResult numericResult = fplNetworkResolve("127.0.0.1", port, &numericHints, endpoints, fplArrayCount(endpoints), &endpointCount);
	NetworkTestsAssertResult(fplNetworkResult_Success, numericResult);
	ftAssertSizeEquals(1, endpointCount);
	fplNetworkEndpoint expectedEndpoint = NetworkTestsMakeLoopbackEndpoint(fplNetworkAddressFamily_IPv4, port);
	bool isExpectedEndpoint = fplNetworkIsEndpointEqual(&expectedEndpoint, &endpoints[0]);
	ftAssertTrue(isExpectedEndpoint);

	// A name with numeric only is not found
	fplNetworkResult nameResult = fplNetworkResolve("localhost", port, &numericHints, endpoints, fplArrayCount(endpoints), &endpointCount);
	NetworkTestsAssertResult(fplNetworkResult_HostNotFound, nameResult);

	// localhost comes from the hosts file and has the IPv4 loopback address
	fplNetworkResolveHints ipv4Hints = fplZeroInit;
	ipv4Hints.family = fplNetworkAddressFamily_IPv4;
	fplNetworkResult localhostResult = fplNetworkResolve("localhost", port, &ipv4Hints, endpoints, fplArrayCount(endpoints), &endpointCount);
	NetworkTestsAssertResult(fplNetworkResult_Success, localhostResult);
	ftAssertTrue(endpointCount >= 1);
	bool isLoopbackEndpoint = fplNetworkIsEndpointEqual(&expectedEndpoint, &endpoints[0]);
	ftAssertTrue(isLoopbackEndpoint);
}

// The local socket file of this process, unique per process because several test runs may share the directory
static bool NetworkTestsMakeLocalPath(char *outPath, const size_t maxPathLen) {
	const char *fileNameFormat = "fpl_test_network_%llu.sock";
	uint64_t processId = fplProcessGetCurrentId();
	char fileName[FPL_NETWORK_LOCAL_PATH_MAX_LENGTH];
	fplStringFormat(fileName, sizeof(fileName), fileNameFormat, (unsigned long long)processId);
#if defined(FPL_PLATFORM_WINDOWS)
	// Windows has no common temporary directory path, the directory of the executable is writable for the tests
	char executablePath[FPL_MAX_PATH_LENGTH];
	char directoryPath[FPL_MAX_PATH_LENGTH];
	fplGetExecutableFilePath(executablePath, sizeof(executablePath));
	fplExtractFilePath(executablePath, directoryPath, sizeof(directoryPath));
#else
	const char *directoryPath = "/tmp";
#endif
	// A path that does not fit is skipped without an argument error
	const size_t pathPartCount = 2;
	const size_t queryPathLen = 0;
	size_t requiredLen = fplPathCombine(fpl_null, queryPathLen, pathPartCount, directoryPath, fileName);
	if (requiredLen >= maxPathLen) {
		return(false);
	}
	fplPathCombine(outPath, maxPathLen, pathPartCount, directoryPath, fileName);
	return(true);
}

// Opens a non-blocking server and connects a non-blocking client to it, returns false when the system does not support the family
static bool NetworkTestsOpenStreamPair(const fplNetworkEndpoint *bindEndpoint, fplNetworkSocket *outServer, fplNetworkSocket *outClient, fplNetworkSocket *outAccepted) {
	fplNetworkAddressFamily family = bindEndpoint->family;
	fplNetworkResult serverCreateResult = fplNetworkSocketCreate(family, fplNetworkSocketType_Stream, fplNetworkSocketFlags_NonBlocking, outServer);
	if (serverCreateResult == fplNetworkResult_NotSupported) {
		ftMsg("  skipped: the system does not support this family\n");
		return(false);
	}
	NetworkTestsAssertResult(fplNetworkResult_Success, serverCreateResult);
	fplNetworkResult bindResult = fplNetworkSocketBind(outServer, bindEndpoint);
	if (bindResult == fplNetworkResult_AddressNotAvailable) {
		ftMsg("  skipped: the system has no loopback address of this family\n");
		fplNetworkSocketClose(outServer);
		return(false);
	}
	NetworkTestsAssertResult(fplNetworkResult_Success, bindResult);
	fplNetworkResult listenResult = fplNetworkSocketListen(outServer, networkTestDefaultBacklog);
	NetworkTestsAssertResult(fplNetworkResult_Success, listenResult);

	// Port zero lets the system choose, the server tells which one
	fplNetworkEndpoint serverEndpoint = fplZeroInit;
	fplNetworkResult localEndpointResult = fplNetworkSocketGetLocalEndpoint(outServer, &serverEndpoint);
	NetworkTestsAssertResult(fplNetworkResult_Success, localEndpointResult);
	if (family != fplNetworkAddressFamily_Local) {
		ftAssertTrue(serverEndpoint.port != networkTestAnyPort);
	}

	// A non-blocking connect may finish at once (local sockets) or later (TCP)
	fplNetworkResult clientCreateResult = fplNetworkSocketCreate(family, fplNetworkSocketType_Stream, fplNetworkSocketFlags_NonBlocking, outClient);
	NetworkTestsAssertResult(fplNetworkResult_Success, clientCreateResult);
	fplNetworkResult connectResult = fplNetworkSocketConnect(outClient, &serverEndpoint);
	if (connectResult != fplNetworkResult_InProgress) {
		NetworkTestsAssertResult(fplNetworkResult_Success, connectResult);
	}

	fplNetworkPollFlags serverFlags = NetworkTestsWaitFor(outServer, fplNetworkPollFlags_Read);
	ftAssertTrue((serverFlags & fplNetworkPollFlags_Read) == fplNetworkPollFlags_Read);
	fplNetworkEndpoint peerEndpoint = fplZeroInit;
	fplNetworkResult acceptResult = fplNetworkSocketAccept(outServer, fplNetworkSocketFlags_NonBlocking, outAccepted, &peerEndpoint);
	NetworkTestsAssertResult(fplNetworkResult_Success, acceptResult);
	ftAssertS32Equals((int32_t)family, (int32_t)peerEndpoint.family);
	ftAssertTrue((outAccepted->flags & fplNetworkSocketFlags_NonBlocking) == fplNetworkSocketFlags_NonBlocking);

	fplNetworkPollFlags clientFlags = NetworkTestsWaitFor(outClient, fplNetworkPollFlags_Write);
	ftAssertTrue((clientFlags & fplNetworkPollFlags_Write) == fplNetworkPollFlags_Write);
	fplNetworkResult connectOutcome = fplNetworkSocketGetError(outClient);
	NetworkTestsAssertResult(fplNetworkResult_Success, connectOutcome);
	return(true);
}

// Ping and pong over a stream, then the client leaves and the server reads the end of the stream
static void NetworkTestsStreamEcho(const fplNetworkEndpoint *bindEndpoint) {
	fplNetworkSocket server = fplZeroInit;
	fplNetworkSocket client = fplZeroInit;
	fplNetworkSocket accepted = fplZeroInit;
	bool opened = NetworkTestsOpenStreamPair(bindEndpoint, &server, &client, &accepted);
	if (!opened) {
		return;
	}

	// Nothing has arrived yet
	char buffer[NETWORK_TEST_BUFFER_SIZE];
	size_t receivedSize = 0;
	fplNetworkResult emptyResult = fplNetworkSocketReceive(&accepted, buffer, sizeof(buffer), fplNetworkReceiveFlags_None, &receivedSize);
	NetworkTestsAssertResult(fplNetworkResult_WouldBlock, emptyResult);

	NetworkTestsSendText(&client, networkTestRequestText);
	NetworkTestsReceiveText(&accepted, networkTestRequestText);
	NetworkTestsSendText(&accepted, networkTestReplyText);
	NetworkTestsReceiveText(&client, networkTestReplyText);

	fplNetworkSocketClose(&client);
	ftAssertFalse(client.isValid);
	fplNetworkPollFlags closedFlags = NetworkTestsWaitFor(&accepted, fplNetworkPollFlags_Read);
	ftAssertTrue((closedFlags & (fplNetworkPollFlags_Read | fplNetworkPollFlags_HangUp)) != 0);
	fplNetworkResult closedResult = fplNetworkSocketReceive(&accepted, buffer, sizeof(buffer), fplNetworkReceiveFlags_None, &receivedSize);
	NetworkTestsAssertResult(fplNetworkResult_Closed, closedResult);

	fplNetworkSocketClose(&accepted);
	fplNetworkSocketClose(&server);
}

static void NetworkTestsStreamEchoIP(const fplNetworkAddressFamily family, const char *familyName) {
	ftMsg("Test Network TCP echo over %s\n", familyName);
	fplNetworkEndpoint bindEndpoint = NetworkTestsMakeLoopbackEndpoint(family, networkTestAnyPort);
	NetworkTestsStreamEcho(&bindEndpoint);
}

static void NetworkTestsStreamEchoLocal(const char *localPath) {
	ftMsg("Test Network local socket echo on '%s'\n", localPath);
	fplNetworkEndpoint bindEndpoint = fplZeroInit;
	bool madeEndpoint = fplNetworkMakeEndpointLocal(localPath, &bindEndpoint);
	ftAssertTrue(madeEndpoint);
	fplFileDelete(localPath);
	NetworkTestsStreamEcho(&bindEndpoint);
	// The socket file stays after the close
	fplFileDelete(localPath);
}

// Ping and pong over datagrams, each side learns the endpoint of the other from the receive
static void NetworkTestsDatagramEcho(const fplNetworkAddressFamily family, const char *familyName) {
	ftMsg("Test Network UDP echo over %s\n", familyName);
	fplNetworkEndpoint bindEndpoint = NetworkTestsMakeLoopbackEndpoint(family, networkTestAnyPort);
	fplNetworkSocket server = fplZeroInit;
	fplNetworkResult serverCreateResult = fplNetworkSocketCreate(family, fplNetworkSocketType_Datagram, fplNetworkSocketFlags_NonBlocking, &server);
	if (serverCreateResult == fplNetworkResult_NotSupported) {
		ftMsg("  skipped: the system does not support this family\n");
		return;
	}
	NetworkTestsAssertResult(fplNetworkResult_Success, serverCreateResult);
	fplNetworkResult serverBindResult = fplNetworkSocketBind(&server, &bindEndpoint);
	if (serverBindResult == fplNetworkResult_AddressNotAvailable) {
		ftMsg("  skipped: the system has no loopback address of this family\n");
		fplNetworkSocketClose(&server);
		return;
	}
	NetworkTestsAssertResult(fplNetworkResult_Success, serverBindResult);
	fplNetworkEndpoint serverEndpoint = fplZeroInit;
	fplNetworkResult serverEndpointResult = fplNetworkSocketGetLocalEndpoint(&server, &serverEndpoint);
	NetworkTestsAssertResult(fplNetworkResult_Success, serverEndpointResult);

	fplNetworkSocket client = fplZeroInit;
	fplNetworkResult clientCreateResult = fplNetworkSocketCreate(family, fplNetworkSocketType_Datagram, fplNetworkSocketFlags_NonBlocking, &client);
	NetworkTestsAssertResult(fplNetworkResult_Success, clientCreateResult);
	fplNetworkResult clientBindResult = fplNetworkSocketBind(&client, &bindEndpoint);
	NetworkTestsAssertResult(fplNetworkResult_Success, clientBindResult);
	fplNetworkEndpoint clientEndpoint = fplZeroInit;
	fplNetworkResult clientEndpointResult = fplNetworkSocketGetLocalEndpoint(&client, &clientEndpoint);
	NetworkTestsAssertResult(fplNetworkResult_Success, clientEndpointResult);

	char buffer[NETWORK_TEST_BUFFER_SIZE];
	size_t receivedSize = 0;
	fplNetworkEndpoint senderEndpoint = fplZeroInit;
	fplNetworkResult emptyResult = fplNetworkSocketReceiveFrom(&server, buffer, sizeof(buffer), fplNetworkReceiveFlags_None, &senderEndpoint, &receivedSize);
	NetworkTestsAssertResult(fplNetworkResult_WouldBlock, emptyResult);

	// Request from the client to the server
	size_t requestSize = fplGetStringLength(networkTestRequestText);
	size_t sentSize = 0;
	fplNetworkResult requestResult = fplNetworkSocketSendTo(&client, networkTestRequestText, requestSize, &serverEndpoint, &sentSize);
	NetworkTestsAssertResult(fplNetworkResult_Success, requestResult);
	ftAssertSizeEquals(requestSize, sentSize);
	fplNetworkPollFlags serverFlags = NetworkTestsWaitFor(&server, fplNetworkPollFlags_Read);
	ftAssertTrue((serverFlags & fplNetworkPollFlags_Read) == fplNetworkPollFlags_Read);
	fplMemoryClear(buffer, sizeof(buffer));
	fplNetworkResult receiveRequestResult = fplNetworkSocketReceiveFrom(&server, buffer, sizeof(buffer) - 1, fplNetworkReceiveFlags_None, &senderEndpoint, &receivedSize);
	NetworkTestsAssertResult(fplNetworkResult_Success, receiveRequestResult);
	ftAssertSizeEquals(requestSize, receivedSize);
	ftAssertStringEquals(networkTestRequestText, buffer);
	bool isClientSender = fplNetworkIsEndpointEqual(&clientEndpoint, &senderEndpoint);
	ftAssertTrue(isClientSender);

	// Reply from the server to the endpoint the request came from
	size_t replySize = fplGetStringLength(networkTestReplyText);
	fplNetworkResult replyResult = fplNetworkSocketSendTo(&server, networkTestReplyText, replySize, &senderEndpoint, &sentSize);
	NetworkTestsAssertResult(fplNetworkResult_Success, replyResult);
	ftAssertSizeEquals(replySize, sentSize);
	fplNetworkPollFlags clientFlags = NetworkTestsWaitFor(&client, fplNetworkPollFlags_Read);
	ftAssertTrue((clientFlags & fplNetworkPollFlags_Read) == fplNetworkPollFlags_Read);
	fplMemoryClear(buffer, sizeof(buffer));
	fplNetworkResult receiveReplyResult = fplNetworkSocketReceiveFrom(&client, buffer, sizeof(buffer) - 1, fplNetworkReceiveFlags_None, &senderEndpoint, &receivedSize);
	NetworkTestsAssertResult(fplNetworkResult_Success, receiveReplyResult);
	ftAssertSizeEquals(replySize, receivedSize);
	ftAssertStringEquals(networkTestReplyText, buffer);
	bool isServerSender = fplNetworkIsEndpointEqual(&serverEndpoint, &senderEndpoint);
	ftAssertTrue(isServerSender);

	fplNetworkSocketClose(&client);
	fplNetworkSocketClose(&server);
}

// A blocking receive without data returns after the receive timeout
static void NetworkTestsReceiveTimeout(void) {
	ftMsg("Test Network receive timeout\n");
	fplNetworkEndpoint bindEndpoint = NetworkTestsMakeLoopbackEndpoint(fplNetworkAddressFamily_IPv4, networkTestAnyPort);
	fplNetworkSocket receiver = fplZeroInit;
	fplNetworkResult createResult = fplNetworkSocketCreate(fplNetworkAddressFamily_IPv4, fplNetworkSocketType_Datagram, fplNetworkSocketFlags_None, &receiver);
	NetworkTestsAssertResult(fplNetworkResult_Success, createResult);
	fplNetworkResult bindResult = fplNetworkSocketBind(&receiver, &bindEndpoint);
	NetworkTestsAssertResult(fplNetworkResult_Success, bindResult);
	fplNetworkResult optionResult = fplNetworkSocketSetOption(&receiver, fplNetworkSocketOption_ReceiveTimeout, networkTestReceiveTimeoutInMilliseconds);
	NetworkTestsAssertResult(fplNetworkResult_Success, optionResult);

	char buffer[NETWORK_TEST_BUFFER_SIZE];
	size_t receivedSize = 0;
	fplTimestamp startTime = fplTimestampQuery();
	fplNetworkResult receiveResult = fplNetworkSocketReceive(&receiver, buffer, sizeof(buffer), fplNetworkReceiveFlags_None, &receivedSize);
	fplTimestamp endTime = fplTimestampQuery();
	NetworkTestsAssertResult(fplNetworkResult_Timeout, receiveResult);
	double elapsedSeconds = fplTimestampElapsed(startTime, endTime);
	if (elapsedSeconds < networkTestReceiveTimeoutMinSeconds || elapsedSeconds >= networkTestReceiveTimeoutMaxSeconds) {
		ftFail("Receive timeout of %d ms took %f seconds", (int)networkTestReceiveTimeoutInMilliseconds, elapsedSeconds);
	}
	ftAssert(elapsedSeconds >= networkTestReceiveTimeoutMinSeconds && elapsedSeconds < networkTestReceiveTimeoutMaxSeconds);
	fplNetworkSocketClose(&receiver);
}

// A connect to a port nobody listens on is refused, Windows retries on localhost and needs about two seconds for that
static void NetworkTestsConnectionRefused(void) {
	ftMsg("Test Network refused connection\n");
	fplNetworkEndpoint bindEndpoint = NetworkTestsMakeLoopbackEndpoint(fplNetworkAddressFamily_IPv4, networkTestAnyPort);

	// A port that was free a moment ago, nobody listens on it after the close
	fplNetworkSocket placeholder = fplZeroInit;
	fplNetworkResult placeholderCreateResult = fplNetworkSocketCreate(fplNetworkAddressFamily_IPv4, fplNetworkSocketType_Stream, fplNetworkSocketFlags_None, &placeholder);
	NetworkTestsAssertResult(fplNetworkResult_Success, placeholderCreateResult);
	fplNetworkResult placeholderBindResult = fplNetworkSocketBind(&placeholder, &bindEndpoint);
	NetworkTestsAssertResult(fplNetworkResult_Success, placeholderBindResult);
	fplNetworkEndpoint closedEndpoint = fplZeroInit;
	fplNetworkResult placeholderEndpointResult = fplNetworkSocketGetLocalEndpoint(&placeholder, &closedEndpoint);
	NetworkTestsAssertResult(fplNetworkResult_Success, placeholderEndpointResult);
	fplNetworkSocketClose(&placeholder);

	fplNetworkSocket client = fplZeroInit;
	fplNetworkResult clientCreateResult = fplNetworkSocketCreate(fplNetworkAddressFamily_IPv4, fplNetworkSocketType_Stream, fplNetworkSocketFlags_NonBlocking, &client);
	NetworkTestsAssertResult(fplNetworkResult_Success, clientCreateResult);
	fplNetworkResult connectResult = fplNetworkSocketConnect(&client, &closedEndpoint);
	if (connectResult == fplNetworkResult_InProgress) {
		// The outcome of a failed non-blocking connect is an error on the socket
		fplNetworkPollFlags returnedFlags = NetworkTestsWaitFor(&client, fplNetworkPollFlags_Write);
		ftAssertTrue((returnedFlags & (fplNetworkPollFlags_Write | fplNetworkPollFlags_Error)) != 0);
		fplNetworkResult connectOutcome = fplNetworkSocketGetError(&client);
		NetworkTestsAssertResult(fplNetworkResult_ConnectionRefused, connectOutcome);
	} else {
		NetworkTestsAssertResult(fplNetworkResult_ConnectionRefused, connectResult);
	}
	fplNetworkSocketClose(&client);
}

// A connect to a local socket file that does not exist
static void NetworkTestsMissingLocalPath(const char *localPath) {
	ftMsg("Test Network missing local socket file\n");
	fplFileDelete(localPath);
	fplNetworkEndpoint missingEndpoint = fplZeroInit;
	bool madeEndpoint = fplNetworkMakeEndpointLocal(localPath, &missingEndpoint);
	ftAssertTrue(madeEndpoint);
	fplNetworkSocket client = fplZeroInit;
	fplNetworkResult createResult = fplNetworkSocketCreate(fplNetworkAddressFamily_Local, fplNetworkSocketType_Stream, fplNetworkSocketFlags_None, &client);
	if (createResult == fplNetworkResult_NotSupported) {
		ftMsg("  skipped: the system does not support local sockets\n");
		return;
	}
	NetworkTestsAssertResult(fplNetworkResult_Success, createResult);
	fplNetworkResult connectResult = fplNetworkSocketConnect(&client, &missingEndpoint);
	NetworkTestsAssertResult(fplNetworkResult_NotFound, connectResult);
	fplNetworkSocketClose(&client);
}

// The pure helpers, they need no fplPlatformInit()
void FPLNetworkTests_Helpers(void) {
	NetworkTestsByteOrder();
	NetworkTestsAddressesIPv4();
	NetworkTestsAddressesIPv6();
	NetworkTestsEndpoints();
	NetworkTestsOutputBuffers();
}

// Every socket function without fplInitFlags_Network, with or without a platform
void FPLNetworkTests_NotInitialized(void) {
	NetworkTestsNotInitialized();
}

// The socket tests, they need fplPlatformInit() with fplInitFlags_Network
void FPLNetworkTests_Sockets(void) {
	char localPath[FPL_NETWORK_LOCAL_PATH_MAX_LENGTH];
	bool hasLocalPath = NetworkTestsMakeLocalPath(localPath, sizeof(localPath));
	NetworkTestsPing();
	NetworkTestsResolve();
	NetworkTestsStreamEchoIP(fplNetworkAddressFamily_IPv4, "IPv4");
	NetworkTestsStreamEchoIP(fplNetworkAddressFamily_IPv6, "IPv6");
	NetworkTestsDatagramEcho(fplNetworkAddressFamily_IPv4, "IPv4");
	NetworkTestsDatagramEcho(fplNetworkAddressFamily_IPv6, "IPv6");
	NetworkTestsReceiveTimeout();
	NetworkTestsConnectionRefused();
	if (hasLocalPath) {
		NetworkTestsStreamEchoLocal(localPath);
		NetworkTestsMissingLocalPath(localPath);
	} else {
		ftMsg("Test Network local sockets skipped: the path of the socket file is too long\n");
	}
}
