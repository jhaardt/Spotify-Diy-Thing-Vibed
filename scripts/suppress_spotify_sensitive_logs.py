Import("env")

# Patches the downloaded SpotifyArduino library before each build:
# - turns off debug/serial output that would print tokens
# - raises the network read timeout, because the "currently playing" response
#   is regularly cut off at the default 2 s (ArduinoJson "IncompleteInput")
# - accepts any 2xx status for player commands (Spotify does not always
#   answer play/pause/next/previous with 204)
# - sends transferPlayback's "play" flag as a JSON boolean
# - getImage(url, Stream*) reads until Content-Length and fails on short
#   downloads instead of leaving a cut-off cover file

import os
import re


project_dir = env.subst("$PROJECT_DIR")
environment = env.subst("$PIOENV")
library_dir = os.path.join(
    project_dir,
    ".pio",
    "libdeps",
    environment,
    "SpotifyArduino",
    "src",
)
library_header = os.path.join(library_dir, "SpotifyArduino.h")
library_source = os.path.join(library_dir, "SpotifyArduino.cpp")

SPOTIFY_TIMEOUT_MS = 5000

for path in (library_header, library_source):
    if not os.path.isfile(path):
        raise RuntimeError("SpotifyArduino dependency was not found at %s" % path)


def patch_file(path, patcher):
    with open(path, "r", encoding="utf-8") as source_file:
        original = source_file.read()
    patched = patcher(original)
    if patched != original:
        with open(path, "w", encoding="utf-8") as source_file:
            source_file.write(patched)


def patch_header(source):
    for macro in ("SPOTIFY_DEBUG", "SPOTIFY_SERIAL_OUTPUT"):
        enabled = "#define %s 1" % macro
        disabled = "//#define %s 1" % macro
        if enabled in source:
            source = source.replace(enabled, disabled, 1)
        elif disabled not in source:
            raise RuntimeError(
                "Unexpected SpotifyArduino header; cannot safely disable %s" % macro
            )

    source, count = re.subn(
        r"#define SPOTIFY_TIMEOUT \d+",
        "#define SPOTIFY_TIMEOUT %d" % SPOTIFY_TIMEOUT_MS,
        source,
        count=1,
    )
    if count != 1:
        raise RuntimeError("Unexpected SpotifyArduino header; SPOTIFY_TIMEOUT not found")
    return source


# getImage(url, Stream*) as shipped stops reading once the connection reports
# closed, even with bytes still in the receive buffer, ignores failed file
# writes (full SPIFFS) and returns true either way: album art arrived cut
# off (e.g. exactly 8192 bytes) and drew half black. This version reads until
# Content-Length is reached and only then returns true.
GET_IMAGE_STREAM_START = "bool SpotifyArduino::getImage(char *imageUrl, Stream *file)\n{"
GET_IMAGE_STREAM_END = "return (totalLength > 0); //Probably could be improved!\n}"
GET_IMAGE_STREAM_MARKER = "// patched v3: read until Content-Length, into RAM"
# End of an older patched version, so a library patched before is patched again
GET_IMAGE_PATCHED_END = "\n    closeClient();\n    return complete;\n}"
GET_IMAGE_STREAM_FIXED = GET_IMAGE_STREAM_START + """
    """ + GET_IMAGE_STREAM_MARKER + """ (scripts/suppress_spotify_sensitive_logs.py)
    int totalLength = commonGetImage(imageUrl);
    bool complete = false;
    if (totalLength > 0)
    {
        skipHeaders(false);
        // Into RAM first, then one write after the connection is closed:
        // SPIFFS writes can stall for a second (garbage collection), long
        // enough for the download to fail. Streams straight to the file only
        // if the heap can't hold the image.
        uint8_t *image = (uint8_t *)malloc(totalLength);
        uint8_t buff[128] = {0};
        int received = 0;
        size_t written = 0;
        bool writeFailed = false;
        unsigned long lastDataAt = millis();
        while (received < totalLength && (client->connected() || client->available() > 0) &&
               millis() - lastDataAt < SPOTIFY_TIMEOUT)
        {
            int size = client->available();
            if (size <= 0)
            {
                yield();
                continue;
            }
            int wanted = totalLength - received;
            if (wanted > size)
                wanted = size;
            if (image == NULL && wanted > (int)sizeof(buff))
                wanted = sizeof(buff);
            int c = client->readBytes(image != NULL ? image + received : buff, wanted);
            if (c <= 0)
                break;
            if (image == NULL && file->write(buff, c) != (size_t)c)
            {
                writeFailed = true;
                break;
            }
            received += c;
            lastDataAt = millis();
        }
        bool connectedAtEnd = client->connected();
        int availableAtEnd = client->available();
        closeClient();

        if (received == totalLength && image != NULL)
        {
            // In chunks: one 30 KB write sometimes came back short after a long
            // SPIFFS garbage collection. A chunk that writes nothing is retried.
            int stalls = 0;
            while (written < (size_t)totalLength && stalls < 3)
            {
                size_t chunk = totalLength - written;
                if (chunk > 4096)
                    chunk = 4096;
                size_t w = file->write(image + written, chunk);
                if (w == 0)
                {
                    stalls++;
                    delay(20);
                    continue;
                }
                written += w;
            }
            writeFailed = written != (size_t)totalLength;
        }
        else if (image == NULL)
        {
            written = received;
        }
        free(image);
        complete = received == totalLength && !writeFailed;
        if (!complete)
        {
            Serial.printf("getImage: %d of %d bytes%s, %u written%s, connected %d, available %d, %lu ms since data\\n",
                          received, totalLength, image != NULL ? "" : " (no RAM, streamed)", (unsigned)written,
                          writeFailed ? ", file write failed" : "", (int)connectedAtEnd, availableAtEnd,
                          millis() - lastDataAt);
        }
        return complete;
    }
    else
    {
        Serial.printf("getImage: no length (%d)\\n", totalLength);
    }

    closeClient();
    return complete;
}"""

TRANSFER_BODY_STRING = r'"{\"device_ids\":[\"%s\"],\"play\":\"%s\"}"'
TRANSFER_BODY_BOOL = r'"{\"device_ids\":[\"%s\"],\"play\":%s}"'


def patch_source(source):
    source = source.replace(
        "return statusCode == 204;",
        "return statusCode >= 200 && statusCode < 300;",
    )
    # transferPlayback sends "play" as a JSON string; the Web API wants a
    # boolean. Used to resume on a device Spotify no longer considers active.
    source = source.replace(TRANSFER_BODY_STRING, TRANSFER_BODY_BOOL)
    if TRANSFER_BODY_BOOL not in source:
        raise RuntimeError("Unexpected SpotifyArduino source; transferPlayback body not found")

    if GET_IMAGE_STREAM_MARKER not in source:
        start = source.find(GET_IMAGE_STREAM_START)
        end_marker = GET_IMAGE_STREAM_END
        end = source.find(end_marker, start)
        if start >= 0 and end < 0:
            end_marker = GET_IMAGE_PATCHED_END
            end = source.find(end_marker, start)
        if start < 0 or end < 0:
            raise RuntimeError("Unexpected SpotifyArduino source; getImage(Stream) not found")
        source = source[:start] + GET_IMAGE_STREAM_FIXED + source[end + len(end_marker):]
    return source


patch_file(library_header, patch_header)
patch_file(library_source, patch_source)
