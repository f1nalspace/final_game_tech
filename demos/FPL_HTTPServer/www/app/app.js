// Live status of FPL_HTTPServer, fetched with XMLHttpRequest
(function () {
	"use strict";

	// Milliseconds between two status requests
	const statusIntervalMilliseconds = 1000;
	// Milliseconds a request may take before it counts as lost
	const requestTimeoutMilliseconds = 3000;
	// Number of requests of the latency measurement
	const latencyRequestCount = 20;
	// Digits after the point of a time in milliseconds
	const millisecondDigits = 2;
	const secondsPerMinute = 60;
	const secondsPerHour = 3600;
	const httpStatusOk = 200;
	const statusUrl = "/fpl-status.json";
	const sampleFileUrl = "/files/hello.txt";

	let pageRequestCount = 0;

	function setText(id, text) {
		const element = document.getElementById(id);
		element.textContent = text;
	}

	function setState(text, isError) {
		const element = document.getElementById("state");
		element.textContent = text;
		element.className = isError ? "state-error" : "state-ok";
	}

	function formatMilliseconds(milliseconds) {
		const text = milliseconds.toFixed(millisecondDigits);
		return text + " ms";
	}

	function formatUptime(totalSeconds) {
		const wholeSeconds = Math.floor(totalSeconds);
		const hours = Math.floor(wholeSeconds / secondsPerHour);
		const minutes = Math.floor((wholeSeconds % secondsPerHour) / secondsPerMinute);
		const seconds = wholeSeconds % secondsPerMinute;
		const minutesText = String(minutes).padStart(2, "0");
		const secondsText = String(seconds).padStart(2, "0");
		return hours + ":" + minutesText + ":" + secondsText;
	}

	// Sends a GET request, calls onDone with the request and the milliseconds it took, or onFailed with the reason
	function sendRequest(url, onDone, onFailed) {
		const request = new XMLHttpRequest();
		const startTime = performance.now();
		request.open("GET", url, true);
		request.timeout = requestTimeoutMilliseconds;
		request.onload = function () {
			const endTime = performance.now();
			const elapsedMilliseconds = endTime - startTime;
			if (request.status === httpStatusOk) {
				onDone(request, elapsedMilliseconds);
			} else {
				onFailed("HTTP " + request.status + " " + request.statusText);
			}
		};
		request.onerror = function () {
			onFailed("The server is not reachable");
		};
		request.ontimeout = function () {
			onFailed("No answer within " + requestTimeoutMilliseconds + " ms");
		};
		request.send();
		++pageRequestCount;
		const countText = String(pageRequestCount);
		setText("pageRequests", countText);
	}

	//
	// Status, asked again one interval after every answer, so a slow server is never flooded
	//
	function scheduleStatus() {
		window.setTimeout(updateStatus, statusIntervalMilliseconds);
	}

	function updateStatus() {
		sendRequest(statusUrl, function (request, elapsedMilliseconds) {
			const status = JSON.parse(request.responseText);
			const openConnectionsText = String(status.openConnections);
			const requestsServedText = String(status.requestsServed);
			const uptimeText = formatUptime(status.uptimeSeconds);
			const roundTripText = formatMilliseconds(elapsedMilliseconds);
			setText("fplVersion", status.fplVersion);
			setText("platform", status.platform);
			setText("openConnections", openConnectionsText);
			setText("requestsServed", requestsServedText);
			setText("uptime", uptimeText);
			setText("roundTrip", roundTripText);
			setState("Connected", false);
			scheduleStatus();
		}, function (reason) {
			setState(reason, true);
			scheduleStatus();
		});
	}

	//
	// Latency: one request after the other, then the fastest, the average and the slowest
	//
	function measureLatency() {
		const button = document.getElementById("measureButton");
		const times = [];
		button.disabled = true;
		setText("latency", "Measuring...");
		function next() {
			if (times.length === latencyRequestCount) {
				const fastest = Math.min.apply(null, times);
				const slowest = Math.max.apply(null, times);
				const total = times.reduce(function (sum, time) {
					return sum + time;
				}, 0);
				const average = total / times.length;
				const fastestText = formatMilliseconds(fastest);
				const averageText = formatMilliseconds(average);
				const slowestText = formatMilliseconds(slowest);
				setText("latency", "fastest " + fastestText + ", average " + averageText + ", slowest " + slowestText);
				button.disabled = false;
				return;
			}
			sendRequest(statusUrl, function (request, elapsedMilliseconds) {
				times.push(elapsedMilliseconds);
				next();
			}, function (reason) {
				setText("latency", reason);
				button.disabled = false;
			});
		}
		next();
	}

	//
	// File: the content and what the headers say about it
	//
	function loadFile() {
		sendRequest(sampleFileUrl, function (request, elapsedMilliseconds) {
			const contentType = request.getResponseHeader("Content-Type");
			const contentLength = request.getResponseHeader("Content-Length");
			const elapsedText = formatMilliseconds(elapsedMilliseconds);
			setText("fileInfo", contentType + ", " + contentLength + " bytes in " + elapsedText);
			setText("fileContent", request.responseText);
		}, function (reason) {
			setText("fileInfo", reason);
			setText("fileContent", "");
		});
	}

	const measureButton = document.getElementById("measureButton");
	const loadButton = document.getElementById("loadButton");
	measureButton.addEventListener("click", measureLatency);
	loadButton.addEventListener("click", loadFile);
	updateStatus();
})();
