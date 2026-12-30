#!/usr/bin/env python3
# Copyright (c) 2026 Muhammad Waleed Badar
#
# SPDX-License-Identifier: GPL-3.0-only
"""One-time authorisation of the "Your Library" view of the zspot sample.

Create an application at https://developer.spotify.com/dashboard with the
Web API enabled and the redirect URI http://127.0.0.1:8888/callback, then run:

  spotify_authorize.py [--save <env-file>]

The script takes the client ID and the client secret of the application from
ZSPOT_WEB_CLIENT_ID and ZSPOT_WEB_CLIENT_SECRET, and asks for the one that is
not set. It opens the Spotify consent page in the browser, receives the
authorisation code on the redirect URI and exchanges it for a refresh token.

A build with CONFIG_ZSPOT_WEB_CREDENTIALS_BUILT_IN=y reads the three values
from ZSPOT_WEB_CLIENT_ID, ZSPOT_WEB_CLIENT_SECRET and ZSPOT_WEB_REFRESH_TOKEN
and carries them to the device, which stores them. The script prints the
export lines of the values the environment does not have yet, or with --save
stores them in the given shell file, e.g. a private one that ~/.bashrc
sources."""
import base64
import getpass
import http.server
import json
import os
import re
import secrets
import sys
import urllib.error
import urllib.parse
import urllib.request
import webbrowser

REDIRECT_URI = "http://127.0.0.1:8888/callback"
REDIRECT_PORT = 8888
SCOPES = "playlist-read-private playlist-read-collaborative user-library-read user-modify-playback-state"

AUTHORIZE_URL = "https://accounts.spotify.com/authorize"
TOKEN_URL = "https://accounts.spotify.com/api/token"


def credential(variable, question, hidden=False):
    """The value of an environment variable, asked for when it is not set."""
    value = os.environ.get(variable)
    if not value:
        value = (getpass.getpass if hidden else input)(question + ": ").strip()
    if not value:
        sys.exit("%s is needed." % variable)
    return value


def authorization_code(client_id):
    """Has the user approve the access in the browser and returns the code."""
    state = secrets.token_urlsafe(16)
    result = {}

    class Callback(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            query = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
            if query.get("state") == [state]:
                result.update(code=query.get("code", [None])[0],
                              error=query.get("error", [None])[0])
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.end_headers()
            self.wfile.write(b"zspot: you can close this page and return to the terminal.\n")

        def log_message(self, *args):
            pass

    url = AUTHORIZE_URL + "?" + urllib.parse.urlencode({
        "response_type": "code", "client_id": client_id, "scope": SCOPES,
        "redirect_uri": REDIRECT_URI, "state": state})
    print("Open this page and approve the access if the browser does not start:\n\n  " + url + "\n")
    webbrowser.open(url)

    with http.server.HTTPServer(("127.0.0.1", REDIRECT_PORT), Callback) as server:
        while not result:
            server.handle_request()
    if not result.get("code"):
        sys.exit("Authorisation failed: %s" % result.get("error"))
    return result["code"]


def refresh_token(client_id, client_secret, code):
    """Exchanges the authorisation code for the refresh token."""
    basic = base64.b64encode(("%s:%s" % (client_id, client_secret)).encode()).decode()
    request = urllib.request.Request(
        TOKEN_URL,
        data=urllib.parse.urlencode({"grant_type": "authorization_code", "code": code,
                                     "redirect_uri": REDIRECT_URI}).encode(),
        headers={"Authorization": "Basic " + basic})
    try:
        with urllib.request.urlopen(request) as response:
            return json.load(response)["refresh_token"]
    except urllib.error.HTTPError as e:
        sys.exit("Token exchange failed: HTTP %d %s" % (e.code, e.read().decode(errors="replace")))


def save(path, exports):
    """Stores the export lines in a shell file, in place of those it had."""
    try:
        with open(path) as f:
            content = f.read()
    except FileNotFoundError:
        content = ""
    for variable in exports:
        content = re.sub(r"^export %s=.*\n?" % variable, "", content, flags=re.M)
    if content and not content.endswith("\n"):
        content += "\n"
    content += "".join(export_line(variable, value) + "\n" for variable, value in exports.items())

    # Only the user reads the file: it holds the secret and the token
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write(content)


def export_line(variable, value):
    return 'export %s="%s"' % (variable, value)


def main():
    save_to = sys.argv[2] if len(sys.argv) == 3 and sys.argv[1] == "--save" else None
    if len(sys.argv) > 1 and not save_to:
        sys.exit(__doc__)

    client_id = credential("ZSPOT_WEB_CLIENT_ID", "Client ID of the application")
    client_secret = credential("ZSPOT_WEB_CLIENT_SECRET", "Client secret of the application",
                               hidden=True)
    token = refresh_token(client_id, client_secret, authorization_code(client_id))

    # What the environment has already is exported somewhere: it stays there
    values = {
        "ZSPOT_WEB_CLIENT_ID": client_id,
        "ZSPOT_WEB_CLIENT_SECRET": client_secret,
        "ZSPOT_WEB_REFRESH_TOKEN": token,
    }
    exports = {variable: value for variable, value in values.items()
               if variable == "ZSPOT_WEB_REFRESH_TOKEN" or not os.environ.get(variable)}
    if save_to:
        save(save_to, exports)
        print("Authorised. %s stored in %s; source that file (or open a new shell)."
              % (" and ".join(exports) + (" is" if len(exports) == 1 else " are"), save_to))
    else:
        print("Authorised. Make this available to the build (keep it out of version control):\n")
        for variable, value in exports.items():
            print("  " + export_line(variable, value))
    print("\nCarry the credentials to the device with one build that has them, then flash")
    print("one without, so that the firmware no longer holds them:\n")
    print("  west build -p -b <board> zspot/app -- -DCONFIG_ZSPOT_WEB_CREDENTIALS_BUILT_IN=y")
    print("  west flash")
    print("  west build -p -b <board> zspot/app")
    print("  west flash")


if __name__ == "__main__":
    main()
