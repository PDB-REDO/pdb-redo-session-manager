# SPDX-License-Identifier: BSD-2-Clause
# 
# Copyright (c) 2026 NKI/AVL, Netherlands Cancer Institute
# 
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are met:
# 
# 1. Redistributions of source code must retain the above copyright notice, this
#    list of conditions and the following disclaimer
# 2. Redistributions in binary form must reproduce the above copyright notice,
#    this list of conditions and the following disclaimer in the documentation
#    and/or other materials provided with the distribution.
# 
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
# ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
# WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
# DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR
# ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
# (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
# LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
# ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
# SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

"""Integration tests for CSRF protection on the password-reset endpoints.

This exercises the public ``POST /reset-change-password`` endpoint and checks
that libzeep's CSRF middleware rejects requests without a matching
``_csrf`` token / ``csrf-token`` cookie pair, while a matching pair is allowed
through to the handler.

It requires a running ``prsmd`` instance (like ``test-api.py``). The
reset-change handler is deliberately called with an invalid reset token, so no
database writes, SMTP access or valid credentials are needed: once CSRF passes,
the handler rejects the token and renders the error page.

Usage::

    python3 test/test-csrf.py --base-url http://localhost:10339
    # when the service is mounted under a context path:
    python3 test/test-csrf.py --base-url http://localhost/prsm

Exit codes: 0 = all checks passed, 1 = a check failed, 2 = server unreachable.
"""

import argparse
import re
import sys

import requests

STRONG_PASSWORD = "Str0ng-Passw0rd!x"
INVALID_TOKEN = "this-is-not-a-valid-reset-token"
INVALID_TOKEN_MESSAGE = "Invalid password reset request"


def get_csrf_token(session: requests.Session, base_url: str):
    """Fetch a CSRF token (and its cookie) from a public page."""
    r = session.get(f"{base_url}/reset-password", timeout=30)
    r.raise_for_status()

    token = r.cookies.get("csrf-token") or session.cookies.get("csrf-token")
    if not token:
        # Fall back to the hidden field the template processor injects.
        m = re.search(r'name="_csrf"[^>]*value="([^"]*)"', r.text)
        if m:
            token = m.group(1)

    return token


def post_reset_change(base_url: str, *, cookie_token=None, csrf=None, header=None):
    data = {
        "token": INVALID_TOKEN,
        "username": "csrf-test-user",
        "new-password": STRONG_PASSWORD,
        "new-password-2": STRONG_PASSWORD,
    }
    if csrf is not None:
        data["_csrf"] = csrf

    # Pass the cookie explicitly: libzeep marks it Secure, and requests would
    # not resend a Secure cookie over plain HTTP (typical for local testing).
    cookies = {"csrf-token": cookie_token} if cookie_token is not None else None

    return requests.post(
        f"{base_url}/reset-change-password",
        data=data,
        cookies=cookies,
        headers=header,
        allow_redirects=False,
        timeout=30,
    )


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Test CSRF protection on POST /reset-change-password"
    )
    parser.add_argument(
        "--base-url",
        default="http://localhost:10339",
        help="Base URL of a running prsmd instance (default: %(default)s)",
    )
    args = parser.parse_args()
    base_url = args.base_url.rstrip("/")

    session = requests.Session()
    try:
        token = get_csrf_token(session, base_url)
    except requests.RequestException as ex:
        print(f"Could not reach {base_url}: {ex}")
        print("Start prsmd first, then rerun this test.")
        return 2

    if not token:
        print("FAIL: the server did not set a csrf-token cookie on GET /reset-password")
        return 1

    checks = []

    # 1. Cookie present, but no _csrf parameter -> middleware must reject.
    r = post_reset_change(base_url, cookie_token=token)
    checks.append(("missing _csrf is rejected", r.status_code == 401, r))

    # 2. Cookie present, but _csrf does not match -> reject.
    r = post_reset_change(base_url, cookie_token=token, csrf="not-the-cookie-value")
    checks.append(("mismatched _csrf is rejected", r.status_code == 401, r))

    # 3. _csrf present, but no csrf-token cookie -> reject.
    r = post_reset_change(base_url, csrf=token)
    checks.append(("missing csrf-token cookie is rejected", r.status_code == 401, r))

    # 4. Matching _csrf + cookie -> middleware passes and the handler runs,
    #    rejecting the deliberately invalid reset token.
    r = post_reset_change(base_url, cookie_token=token, csrf=token)
    passed = r.status_code == 200 and INVALID_TOKEN_MESSAGE in r.text
    checks.append(("matching _csrf reaches the handler", passed, r))

    # 5. Same, but via the X-CSRF-Token header instead of the form field.
    r = post_reset_change(
        base_url, cookie_token=token, header={"X-CSRF-Token": token}
    )
    passed = r.status_code == 200 and INVALID_TOKEN_MESSAGE in r.text
    checks.append(("matching X-CSRF-Token header reaches the handler", passed, r))

    ok = True
    for name, passed, r in checks:
        print(f"{'ok' if passed else 'FAILED':6}  {name} (HTTP {r.status_code})")
        if not passed:
            ok = False
            print(f"         body: {r.text[:200]!r}")

    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
