// Redaction for every log line the cloud mirror prints. One redactor per run. Secrets are
// registered as they appear (the key, each minted access token) and the values of any
// environment variable whose name looks secret are registered up front.
// Why a shape list as well: an error body can echo a token that was never registered.

const SECRET_ENV_NAME = /(KEY|TOKEN|SECRET|PASSWORD|PASSWD|CREDENTIAL|PRIVATE|SA_FILE)/i;
const SHAPES = [
  /-----BEGIN [A-Z ]*PRIVATE KEY-----[\s\S]*?(?:-----END [A-Z ]*PRIVATE KEY-----|$)/g,
  /\bya29\.[\w.-]+/g,                       // Google OAuth access token
  /\beyJ[\w-]+\.[\w-]+\.[\w-]*/g,           // JWT, which covers the signed assertion
  /\beyJ[\w-]{20,}/g,                       // a JWT header alone: what is left when text was cut inside a token
  /\bBearer\s+[\w.~+/=-]+/gi,
];
const MARK = '<redacted>';

export function createRedactor(env = process.env, sink = (line) => console.error(line)) {
  const secrets = new Set();
  const add = (v) => { if (typeof v === 'string' && v.length >= 8) secrets.add(v); };
  for (const [name, value] of Object.entries(env)) if (SECRET_ENV_NAME.test(name)) add(value);

  function redact(text) {
    let s = String(text);
    for (const secret of [...secrets].sort((a, b) => b.length - a.length)) s = s.split(secret).join(MARK);
    for (const shape of SHAPES) s = s.replace(shape, MARK);
    return s;
  }
  const fmt = (a) => (a instanceof Error ? a.message : typeof a === 'object' && a !== null ? JSON.stringify(a) : String(a));
  return { add, redact, log: (...args) => sink(redact(args.map(fmt).join(' '))) };
}
