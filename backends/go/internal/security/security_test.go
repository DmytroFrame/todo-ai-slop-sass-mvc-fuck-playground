package security

import (
	"context"
	"crypto/hmac"
	"crypto/sha256"
	"encoding/base64"
	"strings"
	"testing"

	"taskly/backends/go/internal/config"
)

var cheap = config.Argon2{MemoryKiB: 1024, Iterations: 1, Parallelism: 1}

// The reference vector of spec/README.md §2's format: Argon2id, m=19456, t=2, p=1.
const reference = "$argon2id$v=19$m=19456,t=2,p=1$c29tZXNhbHRzb21lc2FsdA$K13EBUiG7JV+9ZxztmHFTdb7J0WQsnj2V8bZaqyPptE"

func TestArgon2ReferenceVector(t *testing.T) {
	h := NewHasher(config.Argon2{MemoryKiB: 19456, Iterations: 2, Parallelism: 1}, 1)
	ctx := context.Background()
	if v := h.Verify(ctx, "password", reference); !v.Valid || v.NeedsRehash {
		t.Fatalf("reference vector: %+v, want valid without rehash", v)
	}
	if v := h.Verify(ctx, "Password", reference); v.Valid {
		t.Fatal("wrong password accepted")
	}
	// Other parameters than configured: valid, but must be re-hashed.
	if v := NewHasher(cheap, 1).Verify(ctx, "password", reference); !v.Valid || !v.NeedsRehash {
		t.Fatalf("other params: %+v, want valid and rehash", v)
	}
}

func TestHashFormat(t *testing.T) {
	h := NewHasher(cheap, 2)
	ctx := context.Background()
	encoded := h.Hash(ctx, "Sup3r-secret-pass")
	parts := strings.Split(encoded, "$")
	if len(parts) != 6 || parts[1] != "argon2id" || parts[2] != "v=19" || parts[3] != "m=1024,t=1,p=1" {
		t.Fatalf("unexpected PHC string %q", encoded)
	}
	salt, err1 := base64.RawStdEncoding.DecodeString(parts[4])
	tag, err2 := base64.RawStdEncoding.DecodeString(parts[5])
	if err1 != nil || err2 != nil || len(salt) != 16 || len(tag) != 32 {
		t.Fatalf("salt %d bytes, hash %d bytes (want 16, 32, unpadded base64)", len(salt), len(tag))
	}
	if v := h.Verify(ctx, "Sup3r-secret-pass", encoded); !v.Valid || v.NeedsRehash {
		t.Fatalf("own hash: %+v", v)
	}
	if h.Hash(ctx, "Sup3r-secret-pass") == encoded {
		t.Fatal("two hashes share a salt")
	}
}

func TestVerifyRejectsGarbage(t *testing.T) {
	h := NewHasher(cheap, 1)
	ctx := context.Background()
	for _, encoded := range []string{
		"", "plain", "$argon2i$v=19$m=1024,t=1,p=1$c29tZXNhbHRzb21lc2FsdA$K13EBUiG7JV",
		"$argon2id$v=19$m=1,t=1,p=1$c29tZXNhbHRzb21lc2FsdA$K13EBUiG7JV+9ZxztmHFTdb7J0WQsnj2V8bZaqyPptE",
		"pbkdf2_sha256$x$salt$hash",
	} {
		if v := h.Verify(ctx, "password", encoded); v.Valid {
			t.Errorf("%q accepted", encoded)
		}
	}
}

func TestPBKDF2(t *testing.T) {
	// Django: make_password("password", salt="seasalt", hasher="pbkdf2_sha256") with 1000 iterations.
	h := NewHasher(cheap, 1)
	encoded := djangoPBKDF2("password", "seasalt", 1000)
	if v := h.Verify(context.Background(), "password", encoded); !v.Valid || !v.NeedsRehash {
		t.Fatalf("pbkdf2: %+v, want valid and rehash", v)
	}
	if v := h.Verify(context.Background(), "nope", encoded); v.Valid {
		t.Fatal("pbkdf2: wrong password accepted")
	}
}

// djangoPBKDF2 builds a Django hash independently of verifyPBKDF2 (RFC 8018 by hand).
func djangoPBKDF2(password, salt string, iterations int) string {
	mac := hmac.New(sha256.New, []byte(password))
	mac.Write([]byte(salt))
	mac.Write([]byte{0, 0, 0, 1})
	u := mac.Sum(nil)
	out := append([]byte(nil), u...)
	for i := 1; i < iterations; i++ {
		mac.Reset()
		mac.Write(u)
		u = mac.Sum(nil)
		for j := range out {
			out[j] ^= u[j]
		}
	}
	return "pbkdf2_sha256$" + itoa(iterations) + "$" + salt + "$" + base64.StdEncoding.EncodeToString(out)
}

func itoa(n int) string {
	s := ""
	for ; n > 0; n /= 10 {
		s = string(rune('0'+n%10)) + s
	}
	return s
}

func TestDummyHashForUnknownEmail(t *testing.T) {
	if v := NewHasher(cheap, 1).Verify(context.Background(), "not-a-real-password", ""); v.Valid {
		t.Fatal("an empty stored hash must never verify")
	}
}

const secret = "conformance-secret-0123456789abcdef-0123"

func TestJWTRoundTrip(t *testing.T) {
	token := SignAccessToken(7, 42, 1_000_000, 900, secret)
	c, ok := VerifyAccessToken(token, secret, 1_000_000+899)
	if !ok || c.UserID != 7 || c.SessionID != 42 {
		t.Fatalf("got %+v %v", c, ok)
	}
	if _, ok := VerifyAccessToken(token, secret, 1_000_000+900); ok {
		t.Fatal("expired token accepted")
	}
	if _, ok := VerifyAccessToken(token, secret+"x", 1_000_000); ok {
		t.Fatal("token accepted with another secret")
	}
	header, _ := base64.RawURLEncoding.DecodeString(strings.Split(token, ".")[0])
	if string(header) != `{"alg":"HS256","typ":"JWT"}` {
		t.Fatalf("header %s", header)
	}
	payload, _ := base64.RawURLEncoding.DecodeString(strings.Split(token, ".")[1])
	if string(payload) != `{"sub":"7","sid":"42","iat":1000000,"exp":1000900,"typ":"access"}` {
		t.Fatalf("payload %s", payload)
	}
}

func forge(header, payload string) string {
	h := base64.RawURLEncoding.EncodeToString([]byte(header))
	p := base64.RawURLEncoding.EncodeToString([]byte(payload))
	mac := hmac.New(sha256.New, []byte(secret))
	mac.Write([]byte(h + "." + p))
	return h + "." + p + "." + base64.RawURLEncoding.EncodeToString(mac.Sum(nil))
}

func TestJWTRejects(t *testing.T) {
	const now = 100
	good := `{"sub":"1","sid":"2","iat":0,"exp":1000,"typ":"access"}`
	for name, token := range map[string]string{
		"alg none":    forge(`{"alg":"none"}`, good),
		"alg HS512":   forge(`{"alg":"HS512","typ":"JWT"}`, good),
		"typ refresh": forge(`{"alg":"HS256"}`, `{"sub":"1","sid":"2","exp":1000,"typ":"refresh"}`),
		"numeric sub": forge(`{"alg":"HS256"}`, `{"sub":1,"sid":"2","exp":1000,"typ":"access"}`),
		"non-digit":   forge(`{"alg":"HS256"}`, `{"sub":"1a","sid":"2","exp":1000,"typ":"access"}`),
		"no exp":      forge(`{"alg":"HS256"}`, `{"sub":"1","sid":"2","typ":"access"}`),
		"garbage":     "garbage",
		"three dots":  "a.b.c",
		"unsigned":    strings.TrimSuffix(forge(`{"alg":"HS256"}`, good), "x"),
		"empty":       "",
		"too long":    strings.Repeat("a", 5000),
	} {
		if name == "unsigned" {
			parts := strings.Split(token, ".")
			token = parts[0] + "." + parts[1] + "."
		}
		if _, ok := VerifyAccessToken(token, secret, now); ok {
			t.Errorf("%s: accepted", name)
		}
	}
	if _, ok := VerifyAccessToken(forge(`{"alg":"HS256","typ":"JWT"}`, good), secret, now); !ok {
		t.Error("a well-formed token was rejected")
	}
}

func TestTokens(t *testing.T) {
	tok := RandomToken("rt_")
	if !strings.HasPrefix(tok, "rt_") || len(tok) != 3+43 || strings.ContainsAny(tok, "+/=") {
		t.Fatalf("token %q", tok)
	}
	if SHA256Hex("abc") != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" {
		t.Fatal("sha256 hex")
	}
}
