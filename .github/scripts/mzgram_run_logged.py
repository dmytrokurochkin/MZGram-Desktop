#!/usr/bin/env python3
"""Runs a build command and, when it fails, repeats its errors as annotations.

A build log is tens of thousands of lines long and opens only for signed-in
users; the annotations are on the run's own page. The output is passed on as
it comes and the exit code is the command's own.

Usage: mzgram_run_logged.py command [argument ...]
"""

import collections
import re
import subprocess
import sys

ERROR = re.compile(
    r"\berror\b\s*(?:[:\[]|[A-Z]+\d+)|\berror LNK\d+|undefined reference"
    r"|^FAIL(?:ED)?\b|CMake Error|ninja: build stopped|make: \*\*\*"
    r"|^\s*\w*(?:Error|Exception): |^fatal: |No space left",
    re.IGNORECASE)
SECRET = re.compile(r"(TDESKTOP_API_(?:ID|HASH)\W{1,2})[^\s\"']+")

ERRORS = 60  # the first ones: the rest usually follows from them
TAIL = 60
WIDTH = 400
CHUNK = 3500  # a longer annotation is cut
CHUNKS = 4  # per title, a step shows ten annotations at most


def annotations(title, lines):
    result = []
    part = []
    size = 0
    for line in lines:
        text = SECRET.sub(r"\1***", line.rstrip())[:WIDTH]
        if part and size + len(text) > CHUNK:
            result.append(part)
            part = []
            size = 0
        part.append(text)
        size += len(text) + 1
    if part:
        result.append(part)
    if title == "Log end":
        result = result[-CHUNKS:]
    for part in result[:CHUNKS]:
        text = "\n".join(part)
        for symbol, code in (("%", "%25"), ("\r", "%0D"), ("\n", "%0A")):
            text = text.replace(symbol, code)
        yield "::error title=%s::%s" % (title, text)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    errors = []
    tail = collections.deque(maxlen=TAIL)
    process = subprocess.Popen(
        sys.argv[1:],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT)
    for raw in process.stdout:
        sys.stdout.buffer.write(raw)
        sys.stdout.buffer.flush()
        line = raw.decode("utf-8", "replace")
        if line.strip():
            tail.append(line)
            if len(errors) < ERRORS and ERROR.search(line):
                errors.append(line)
    code = process.wait()
    if code:
        output = list(annotations("Errors", errors))
        output += annotations("Log end", tail)
        sys.stdout.buffer.write(("\n".join(output) + "\n").encode("utf-8"))
        sys.stdout.buffer.flush()
    sys.exit(code if 0 <= code < 256 else 1)


if __name__ == "__main__":
    main()
