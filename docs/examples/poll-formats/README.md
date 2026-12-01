# Poll response formats

This runnable ABI 3 example requires firmware 0.2.0 or later. Its endpoints
use a reserved example domain, and the simulator supplies the responses.

| Poll | Request | Response handling |
| --- | --- | --- |
| MIME GET | GET | A JSON or XML MIME type delivers a complete document. The two tests exercise both. |
| XML POST | POST with an XML query body | The explicit XML format overrides the fixture's incorrect text/plain MIME type. |
| JSON pick | GET | Explicit JSON also overrides text/plain. The existing JSON path reaches app_on_picked(). |
| Untyped | GET | application/octet-stream reaches app_on_data() as raw bytes. |

The XML and JSON bodies resemble Plex and Jellyfin responses. The POST queries
a test service. Its request body and Content-Type are separate from the
response format. Scheduled POST requests can also happen after boot or
settings changes, so choose an operation that is safe to repeat.

Set format at application level to apply a default to scheduled and on-demand
requests. A poll can override it. With the field omitted at both levels,
Perinkpheral OS uses the response MIME type. Explicit raw forces byte streaming even
if the server labels the body as JSON or XML. For example, a download-only app
can set `"format": "raw"` in its manifest.

The example registers a 1,024-byte buffer and receives complete documents in
app_on_document(). XML node queries return ordinals or standard negative errors.
xml_attr() returns a byte length without NUL, including zero for an empty
attribute. The example passes HOST_XML_LABEL, reserves one byte in title and
appends its own terminator. xml_attrs() projection fields remain terminated.
Because the example also exports app_on_data(), it receives
chunks before completion and ignores them except for the Untyped poll.
Polls using JSON pick call only app_on_picked().
Applications that do not register a document buffer can keep processing
recognized formats with their own streaming parser in app_on_data().

From the perinkpheral-os checkout, set WASI_SDK_PATH and run:

```sh
tools/perinkpheral build docs/examples/poll-formats/poll-formats --out build/poll-formats
tools/perinkpheral sim-test docs/examples/poll-formats/tests
```
