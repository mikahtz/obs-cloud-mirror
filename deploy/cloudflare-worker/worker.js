/**
 * Cloudflare Worker: Secure OAuth 2.0 Token Exchange Proxy for OBS Cloud Mirror
 *
 * Keeps Google's `client_secret` strictly on the server edge so public desktop
 * binaries (.dll) NEVER contain embedded secrets.
 *
 * Environment secrets to configure in Cloudflare (`wrangler secret put ...`):
 *   - GOOGLE_CLIENT_ID
 *   - GOOGLE_CLIENT_SECRET
 */

export default {
  async fetch(request, env) {
    if (request.method === "OPTIONS") {
      return new Response(null, {
        headers: {
          "Access-Control-Allow-Origin": "*",
          "Access-Control-Allow-Methods": "POST, OPTIONS",
          "Access-Control-Allow-Headers": "Content-Type",
        },
      });
    }

    if (request.method !== "POST") {
      return new Response("Method Not Allowed", { status: 405 });
    }

    const url = new URL(request.url);
    if (url.pathname !== "/oauth/google/token") {
      return new Response("Not Found", { status: 404 });
    }

    let payload;
    try {
      payload = await request.json();
    } catch {
      return json({ error: "invalid_json" }, 400);
    }

    const params = new URLSearchParams();
    params.set("client_id", env.GOOGLE_CLIENT_ID);
    params.set("client_secret", env.GOOGLE_CLIENT_SECRET);

    if (payload.grant_type === "authorization_code") {
      if (!payload.code || !payload.code_verifier || !payload.redirect_uri) {
        return json({ error: "missing_parameters" }, 400);
      }
      // Restrict redirect URI to loopback only
      if (!/^http:\/\/127\.0\.0\.1:\d+\/callback$/.test(payload.redirect_uri)) {
        return json({ error: "invalid_redirect_uri" }, 400);
      }
      params.set("grant_type", "authorization_code");
      params.set("code", payload.code);
      params.set("code_verifier", payload.code_verifier);
      params.set("redirect_uri", payload.redirect_uri);
    } else if (payload.grant_type === "refresh_token") {
      if (!payload.refresh_token) {
        return json({ error: "missing_refresh_token" }, 400);
      }
      params.set("grant_type", "refresh_token");
      params.set("refresh_token", payload.refresh_token);
    } else {
      return json({ error: "unsupported_grant_type" }, 400);
    }

    const googleResp = await fetch("https://oauth2.googleapis.com/token", {
      method: "POST",
      headers: { "Content-Type": "application/x-www-form-urlencoded" },
      body: params.toString(),
    });

    const text = await googleResp.text();
    return new Response(text, {
      status: googleResp.status,
      headers: { "Content-Type": "application/json" },
    });
  },
};

function json(obj, status = 200) {
  return new Response(JSON.stringify(obj), {
    status,
    headers: { "Content-Type": "application/json" },
  });
}
