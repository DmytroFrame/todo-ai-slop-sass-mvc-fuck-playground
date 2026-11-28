package security

import (
	"crypto/hmac"
	"crypto/rand"
	"crypto/sha256"
	"encoding/base64"
	"encoding/hex"
	"encoding/json"
	"strconv"
	"strings"
)

// HS256 access tokens (spec/README.md §1, "Access token").

var (
	b64url    = base64.RawURLEncoding
	jwtHeader = b64url.EncodeToString([]byte(`{"alg":"HS256","typ":"JWT"}`))
)

const maxTokenLength = 4096

// Claims are what an access token proves.
type Claims struct {
	UserID    int64
	SessionID int64
}

func sign(data, secret string) []byte {
	m := hmac.New(sha256.New, []byte(secret))
	m.Write([]byte(data))
	return m.Sum(nil)
}

// SignAccessToken issues a token for the session, valid for ttl seconds from now.
func SignAccessToken(userID, sessionID, now, ttl int64, secret string) string {
	payload := `{"sub":"` + strconv.FormatInt(userID, 10) + `","sid":"` + strconv.FormatInt(sessionID, 10) +
		`","iat":` + strconv.FormatInt(now, 10) + `,"exp":` + strconv.FormatInt(now+ttl, 10) + `,"typ":"access"}`
	data := jwtHeader + "." + b64url.EncodeToString([]byte(payload))
	return data + "." + b64url.EncodeToString(sign(data, secret))
}

func decodeSegment(s string) ([]byte, error) {
	return b64url.DecodeString(strings.TrimRight(s, "="))
}

func positiveID(s string) (int64, bool) {
	if s == "" || len(s) > 18 {
		return 0, false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return 0, false
		}
	}
	n, err := strconv.ParseInt(s, 10, 64)
	return n, err == nil && n > 0
}

// VerifyAccessToken checks the signature (exactly HS256), an unexpired exp,
// typ = access and numeric string ids.
func VerifyAccessToken(token, secret string, now int64) (Claims, bool) {
	if token == "" || len(token) > maxTokenLength {
		return Claims{}, false
	}
	parts := strings.Split(token, ".")
	if len(parts) != 3 {
		return Claims{}, false
	}
	given, err := decodeSegment(parts[2])
	if err != nil || !hmac.Equal(given, sign(parts[0]+"."+parts[1], secret)) {
		return Claims{}, false
	}
	var header struct {
		Alg string `json:"alg"`
	}
	raw, err := decodeSegment(parts[0])
	if err != nil || json.Unmarshal(raw, &header) != nil || header.Alg != "HS256" {
		return Claims{}, false
	}
	var c struct {
		Sub string  `json:"sub"`
		Sid string  `json:"sid"`
		Exp float64 `json:"exp"`
		Typ string  `json:"typ"`
	}
	raw, err = decodeSegment(parts[1])
	if err != nil || json.Unmarshal(raw, &c) != nil || c.Typ != "access" || c.Exp <= float64(now) {
		return Claims{}, false
	}
	uid, ok1 := positiveID(c.Sub)
	sid, ok2 := positiveID(c.Sid)
	if !ok1 || !ok2 {
		return Claims{}, false
	}
	return Claims{UserID: uid, SessionID: sid}, true
}

// RandomToken is prefix + base64url(32 random bytes): rt_… refresh, tk_… API
// tokens, and email links (no prefix).
func RandomToken(prefix string) string {
	var b [32]byte
	_, _ = rand.Read(b[:])
	return prefix + b64url.EncodeToString(b[:])
}

// SHA256Hex is how every token is stored: lowercase hex SHA-256.
func SHA256Hex(s string) string {
	sum := sha256.Sum256([]byte(s))
	return hex.EncodeToString(sum[:])
}
