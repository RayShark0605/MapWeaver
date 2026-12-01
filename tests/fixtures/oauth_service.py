"""临时 PKCE 发行方。凭据、原始表单与授权 URL 不落请求账本；资源另外验证实际身份。"""
import base64
import hashlib
import json
import re
import secrets
import time
from urllib.parse import parse_qsl, urlencode, urlsplit


def unique_pairs(text):
    pairs = parse_qsl(text, keep_blank_values=True, max_num_fields=15)
    fields = dict(pairs)
    return fields if len(fields) == len(pairs) else {}


def authorize(handler, owner):
    fields = unique_pairs(urlsplit(handler.path).query)
    if (set(fields) != {"tenant", "client_id", "response_type", "redirect_uri", "scope", "state", "code_challenge", "code_challenge_method"} or fields["tenant"] != "Arc+GIS"
            or fields["client_id"] != "installed-public-client" or fields["response_type"] != "code" or fields["scope"] != "map.read"
            or fields["code_challenge_method"] != "S256" or not all(re.fullmatch(r"[A-Za-z0-9_-]{43}", fields[k]) for k in ("state", "code_challenge"))):
        handler.respond(400, b"invalid registration")
        return
    redirect = urlsplit(fields["redirect_uri"])
    if redirect.scheme != "http" or redirect.hostname != "127.0.0.1" or not redirect.port or redirect.path != "/map/callback" or redirect.query or redirect.fragment:
        handler.respond(400, b"unregistered redirect")
        return
    code = secrets.token_urlsafe(24)
    with owner.lock:
        owner.oauth_codes[code] = (fields["client_id"], fields["redirect_uri"], fields["code_challenge"])
    handler.respond(302, b"", {"Location": fields["redirect_uri"] + "?" + urlencode({"code": code, "state": fields["state"], "iss": owner.urls["valid"] + "/oauth-fixture"}), "Cache-Control": "no-store"})


def token(handler, owner, route):
    owner.record(route)
    try:
        size = int(handler.headers.get("Content-Length", "0"))
        if size <= 0 or size > 16384 or not handler.headers.get("Content-Type", "").startswith("application/x-www-form-urlencoded"):
            raise ValueError()
        fields = unique_pairs(handler.rfile.read(size).decode("utf-8"))
    except (ValueError, UnicodeError):
        fields = {}
    if owner.oauth_renewal and fields.get("grant_type") == "refresh_token":
        refresh(handler, owner, route, fields)
        return
    if set(fields) == {"grant_type", "client_id", "code", "redirect_uri", "code_verifier", "f"} and fields["grant_type"] == "authorization_code" and fields["f"] == "json" and handler.headers.get("Authorization") is None and unique_pairs(urlsplit(handler.path).query) == {"tenant": "Arc+GIS"}:
        with owner.lock:
            saved = owner.oauth_codes.pop(fields["code"], None)
        try:
            challenge = base64.urlsafe_b64encode(hashlib.sha256(fields["code_verifier"].encode("ascii")).digest()).rstrip(b"=").decode()
        except UnicodeEncodeError:
            challenge = None
        if saved == (fields["client_id"], fields["redirect_uri"], challenge):
            owner.record("/oauth-observed/validated-proof")
            if route.endswith("token-refused"):
                handler.respond(200, b'{"error":"invalid_grant"}', {"Content-Type": "application/json"})
                return
            if route.endswith("token-redirect"):
                handler.respond(307, b"", {"Location": owner.urls["valid"] + "/oauth-fixture/no-replay"})
                return
            data = {"access_token": "fixture.blue", "refresh_token": "synthetic-refresh-private", "expires_in": 300, "ssl": True}
            if owner.oauth_renewal:
                with owner.lock:
                    access = secrets.token_urlsafe(24)
                    owner.oauth_access[access] = 0
                    owner.oauth_refresh = secrets.token_urlsafe(24)
                    lifetime = 16 if owner.oauth_renewal == "desktop-native" else 6 if owner.oauth_renewal.startswith("desktop-") else 2
                    data = {"access_token": access, "expires_in": lifetime, "ssl": True}
                    if owner.oauth_renewal not in ("none", "desktop-none"):
                        data["refresh_token"] = owner.oauth_refresh
            handler.respond(200, json.dumps(data).encode(), {"Content-Type": "application/json"})
            return
    handler.respond(200, b'{"error":"invalid_grant"}', {"Content-Type": "application/json"})


def allow_resource(handler, owner, route):
    bearer = handler.headers.get("Authorization", "")
    if route.startswith("/arcgis-output/"):
        if not bearer:
            owner.record("/oauth-observed/anonymous-output")
        return not bearer
    with owner.lock:
        number = owner.oauth_access.get(bearer.removeprefix("Bearer ")) if bearer.startswith("Bearer ") else None
    if number is None:
        return False
    handler.oauth_generation = number
    owner.record("/oauth-observed/resource-" + str(number))
    return True


def refresh(handler, owner, route, fields):
    if (route != "/oauth-fixture/token" or unique_pairs(urlsplit(handler.path).query) != {"tenant": "Arc+GIS"}
            or set(fields) != {"grant_type", "client_id", "refresh_token", "f"} or fields["f"] != "json"
            or fields["client_id"] != "installed-public-client" or handler.headers.get("Authorization")):
        handler.respond(400, b"invalid refresh shape")
        return
    with owner.lock:
        valid = bool(owner.oauth_refresh) and fields["refresh_token"] == owner.oauth_refresh
        old = owner.oauth_refresh
        if valid:
            owner.oauth_refresh = ""   # 并发或轮换后再持旧值都不能通过。
    if not valid:
        owner.record("/oauth-observed/reused-or-wrong-refresh")
        handler.respond(200, b'{"error":"invalid_grant"}', {"Content-Type": "application/json"})
        return
    owner.record("/oauth-observed/refresh-post")
    if owner.oauth_renewal in ("cancel", "revoke"):
        owner.oauth_release.wait(6)
    else:
        time.sleep(0.15)
    if owner.oauth_renewal == "desktop-forget":
        time.sleep(1.2)
        owner.record("/oauth-observed/late-reply")
    if owner.oauth_renewal in ("refused", "desktop-refused"):
        handler.respond(200, b'{"error":"invalid_grant"}', {"Content-Type": "application/json"})
        return
    if owner.oauth_renewal == "redirect":
        handler.respond(307, b"", {"Location": owner.urls["valid"] + "/oauth-fixture/no-replay"})
        return
    with owner.lock:
        owner.oauth_generation += 1
        number = owner.oauth_generation
        access = secrets.token_urlsafe(24)
        owner.oauth_access = {access: number}
        data = {"access_token": access, "expires_in": 3 if owner.oauth_renewal in ("desktop-remember", "desktop-native") and number == 1 else 300}
        if number % 2:
            owner.oauth_refresh = secrets.token_urlsafe(24)
            data["refresh_token"] = owner.oauth_refresh
        else:
            owner.oauth_refresh = old
    handler.respond(200, json.dumps(data).encode(), {"Content-Type": "application/json"})
