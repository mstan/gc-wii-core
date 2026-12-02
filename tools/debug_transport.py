# SPDX-License-Identifier: MIT
"""Bounded persistent newline transport with caller-owned wire policy."""
import json
import socket


class JsonLineClient:
    def __init__(self, port, *, encode, validate, max_response,
                 connect_timeout=15, read_timeout=30):
        if type(max_response) is not int or max_response < 2:
            raise ValueError('A positive response bound is required')
        self.encode, self.validate, self.max_response = encode, validate, max_response
        self.socket = socket.create_connection(('127.0.0.1', port), timeout=connect_timeout)
        self.socket.settimeout(read_timeout)
        self.stream = self.socket.makefile('rb')
        self.closed = False

    def command(self, value):
        if self.closed:
            raise RuntimeError('Debug connection is closed; reconnect before another command')
        payload = self.encode(value)
        if not isinstance(payload, bytes) or b'\n' in payload or b'\r' in payload:
            raise ValueError('Expected one encoded command without a newline')
        # A timed-out read may leave an ambiguous pending mutation. Never retry
        # or resend it; discard this connection and let the caller inspect state.
        try:
            self.socket.sendall(payload + b'\n')
            line = self.stream.readline(self.max_response)
            if not line.endswith(b'\n'):
                raise RuntimeError('Missing or oversized control response')
            response = json.loads(line)
        except BaseException:
            self.close()
            raise
        return self.validate(response, value)

    def close(self):
        if not self.closed:
            self.closed = True
            try:
                self.stream.close()
            finally:
                self.socket.close()

    def __enter__(self):
        return self

    def __exit__(self, *error):
        self.close()
