// SPDX-License-Identifier: MIT
package dev.perinkpheral.core.simulator

import com.sun.net.httpserver.HttpServer
import dev.perinkpheral.core.Json
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import kotlin.concurrent.thread

object SimulatorHeadersTest {
    @JvmStatic fun main(args: Array<String>) {
        val server = HttpServer.create(InetSocketAddress(InetAddress.getLoopbackAddress(), 0), 0)
        server.createContext("/auth") { exchange ->
            exchange.responseHeaders.add("X-NDM-Realm", "router")
            exchange.responseHeaders.add("X-NDM-Challenge", "challenge")
            exchange.responseHeaders.add("Set-Cookie", "sid=one; Path=/")
            exchange.responseHeaders.add("Set-Cookie", "other=two; Expires=Wed, 21 Oct 2030 07:28:00 GMT")
            exchange.sendResponseHeaders(401, -1)
            exchange.close()
        }
        server.createContext("/overflow") { exchange ->
            exchange.responseHeaders.add("A-Large", "x".repeat(1200))
            exchange.responseHeaders.add("ETag", "still-metadata")
            exchange.sendResponseHeaders(200, -1)
            exchange.close()
        }
        server.createContext("/redirect") { exchange ->
            exchange.responseHeaders.add("Location", "/auth")
            exchange.responseHeaders.add("Set-Cookie", "redirect=separate")
            exchange.sendResponseHeaders(302, -1)
            exchange.close()
        }
        server.createContext("/selection") { exchange ->
            exchange.responseHeaders.add("Content-Type", exchange.requestURI.query)
            val bytes = ByteArray(48) { 'x'.code.toByte() }
            exchange.sendResponseHeaders(200, bytes.size.toLong())
            exchange.responseBody.use { it.write(bytes) }
        }
        server.createContext("/conflict") { exchange ->
            exchange.responseHeaders.add("A-large", "x".repeat(1400))
            exchange.responseHeaders.add("Content-Type", "application/json")
            exchange.responseHeaders.add("Content-Type", "application/xml")
            exchange.sendResponseHeaders(200, -1)
            exchange.close()
        }
        server.createContext("/slow-throttle") { exchange ->
            exchange.responseHeaders.add("Retry-After", "1")
            exchange.sendResponseHeaders(429, 2)
            exchange.responseBody.use {
                it.write('x'.code)
                it.flush()
                Thread.sleep(1200)
                it.write('y'.code)
            }
        }
        server.start()
        try {
            Socket(InetAddress.getLoopbackAddress(), SimulatorNetwork.port()).use { socket ->
                val reader = socket.getInputStream().bufferedReader()
                val writer = socket.getOutputStream().bufferedWriter()
                fun get(path: String, policy: Map<String, Any> = emptyMap()): Map<*, *> {
                    val request = mapOf(
                        "method" to "GET",
                        "url" to "http://127.0.0.1:${server.address.port}$path",
                        "headers" to emptyMap<String, String>(),
                        "body" to "",
                        "max" to 1024,
                        "timeout" to 3,
                    )
                    writer.write(Json.write(request + policy) + "\n")
                    writer.flush()
                    if (policy["headerEvents"] == true) {
                        val event = Json.parse(reader.readLine()) as Map<*, *>
                        check(event["event"] == "headers") { event }
                        val received = System.nanoTime()
                        val answer = Json.parse(reader.readLine()) as Map<*, *>
                        check((System.nanoTime() - received) / 1_000_000 >= 1000) {
                            "headers arrived after the slow body"
                        }
                        return answer
                    }
                    return Json.parse(reader.readLine()) as Map<*, *>
                }
                check(get("/slow-throttle", mapOf("headerEvents" to true))["httpStatus"] == 429L)
                val delayed = get("/slow-throttle")
                check(delayed["httpStatus"] == 429L && (delayed["bodyElapsedMs"] as Long) >= 1000L) { delayed }
                val limits = mapOf("max" to 8, "rawMax" to 64, "values" to true, "formatPolicy" to 0)
                check(get("/selection?text/plain", limits)["status"] == -7L)
                check(get("/selection?application/vendor+json", limits)["status"] == -7L)
                check(get("/selection?text/plain", limits + ("formatPolicy" to 1))["status"] == -7L)
                val conflict = get("/conflict")
                check(conflict["headers_overflow"] == true && conflict["mimeFormat"] == 0L)
                val overflowXml = get("/selection?application/xml", limits + ("rawMax" to 12))
                check(overflowXml["status"] == -7L && overflowXml["mimeFormat"] == 2L)
                check((overflowXml["headers"] as Map<*, *>)["content-type"] == listOf("application/xml"))
                val truncated = ServerSocket(0, 1, InetAddress.getLoopbackAddress()).use { endpoint ->
                    val responder = thread(isDaemon = true) {
                        endpoint.accept().use { client ->
                            val input = client.getInputStream().bufferedReader()
                            while (!input.readLine().isNullOrEmpty()) { /* consume request headers */ }
                            client.getOutputStream().write(
                                (
                                    "HTTP/1.1 200 OK\r\nContent-Length: 100\r\n" +
                                        "Content-Type: application/vnd.receiver+xml\r\n" +
                                        "X-Response-Test: body-ended-early\r\nConnection: close\r\n\r\n<r"
                                    ).toByteArray(),
                            )
                        }
                    }
                    get("/truncated", limits + ("url" to "http://127.0.0.1:${endpoint.localPort}/truncated"))
                        .also { responder.join(3000) }
                }
                check(truncated["status"] == -2L && truncated["mimeFormat"] == 2L) { truncated }
                check((truncated["headers"] as Map<*, *>)["x-response-test"] == listOf("body-ended-early"))
                val challenge = get("/auth")
                check(challenge["status"] == 401L)
                val headers = challenge["headers"] as Map<*, *>
                check(headers["x-ndm-realm"] == listOf("router"))
                check(headers["x-ndm-challenge"] == listOf("challenge"))
                check(
                    headers["set-cookie"] == listOf(
                        "sid=one; Path=/",
                        "other=two; Expires=Wed, 21 Oct 2030 07:28:00 GMT",
                    ),
                )
                check(challenge["headers_overflow"] == false)
                val overflow = get("/overflow")
                check(overflow["headers_overflow"] == true)
                check((overflow["metadata"] as Map<*, *>)["etag"] == "still-metadata")
                val redirected = get("/redirect")
                check(redirected["status"] == 302L)
                check((redirected["headers"] as Map<*, *>)["set-cookie"] == listOf("redirect=separate"))
                val again = get("/auth")["headers"] as Map<*, *>
                check(again["set-cookie"] == headers["set-cookie"])
                check(again["x-ndm-realm"] == listOf("router"))
            }
        } finally {
            server.stop(0)
        }
        println(
            "Simulator response headers: challenge, separate cookies, bounded capture, metadata and exchanges passed.",
        )
    }
}
