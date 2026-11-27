const GAS_URL = "(тут має бути посилання /exec вашого вебдодатка Google Apps Script)";

export default {
  async fetch(request, env, ctx) {
    if (request.method !== "POST") {
      return new Response("OK", { status: 200 });
    }

    const body = await request.text();

    ctx.waitUntil(
      (async () => {
        try {
          const res = await fetch(GAS_URL, {
            method: "POST",
            headers: { "Content-Type": "application/json" },
            body,
            redirect: "follow",
          });
          if (!res.ok) {
            console.error("GAS response status:", res.status);
          }
        } catch (err) {
          console.error("GAS fetch error:", err);
        }
      })()
    );

    return new Response("OK", { status: 200 });
  },
};
