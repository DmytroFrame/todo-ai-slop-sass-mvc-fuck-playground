// Package security holds password hashing, access tokens (JWT) and random tokens
// (spec/README.md §1, §2).
package security

import (
	"context"
	"crypto/pbkdf2"
	"crypto/rand"
	"crypto/sha256"
	"crypto/subtle"
	"encoding/base64"
	"fmt"
	"regexp"
	"strconv"
	"strings"
	"sync"
	"time"

	"golang.org/x/crypto/argon2"

	"taskly/backends/go/internal/config"
	"taskly/backends/go/internal/reqctx"
)

// Verification is the result of checking a password against a stored hash.
type Verification struct {
	Valid bool
	// NeedsRehash: PBKDF2, or Argon2 with other parameters than configured.
	NeedsRehash bool
}

// Hasher hashes passwords with Argon2id: PHC strings with a 16-byte salt and a
// 32-byte hash. Django-style pbkdf2_sha256 hashes are verified (and upgraded by
// the caller). At most HASH_CONCURRENCY hashes run at once, since each one
// allocates ARGON2_MEMORY_KIB.
type Hasher struct {
	params config.Argon2
	slots  chan struct{}
	dummy  func() string
}

// NewHasher returns a hasher with the configured cost and concurrency.
func NewHasher(params config.Argon2, concurrency int) *Hasher {
	h := &Hasher{params: params, slots: make(chan struct{}, concurrency)}
	h.dummy = sync.OnceValue(func() string { return h.hash("not-a-real-password") })
	return h
}

var b64 = base64.RawStdEncoding

// run holds a hashing slot for fn and records the time, waiting included, as `hash`.
func (h *Hasher) run(ctx context.Context, fn func()) {
	started := time.Now()
	h.slots <- struct{}{}
	defer func() {
		<-h.slots
		reqctx.AddHash(ctx, time.Since(started))
	}()
	fn()
}

func (h *Hasher) hash(password string) string {
	salt := make([]byte, 16)
	_, _ = rand.Read(salt)
	p := h.params
	tag := argon2.IDKey([]byte(password), salt, p.Iterations, p.MemoryKiB, p.Parallelism, 32)
	return fmt.Sprintf("$argon2id$v=19$m=%d,t=%d,p=%d$%s$%s", p.MemoryKiB, p.Iterations, p.Parallelism,
		b64.EncodeToString(salt), b64.EncodeToString(tag))
}

// Hash returns the Argon2id PHC string of password.
func (h *Hasher) Hash(ctx context.Context, password string) string {
	var out string
	h.run(ctx, func() { out = h.hash(password) })
	return out
}

// Verify checks password against encoded; with encoded == "" it checks a dummy hash,
// so the time spent doesn't reveal whether an account exists.
func (h *Hasher) Verify(ctx context.Context, password, encoded string) Verification {
	target := encoded
	if target == "" {
		target = h.dummy()
	}
	var v Verification
	h.run(ctx, func() { v = h.check(password, target) })
	if encoded == "" {
		return Verification{}
	}
	return v
}

var phc = regexp.MustCompile(`^\$argon2id\$v=19\$m=(\d+),t=(\d+),p=(\d+)\$([A-Za-z0-9+/]+)\$([A-Za-z0-9+/]+)$`)

func (h *Hasher) check(password, encoded string) Verification {
	if strings.HasPrefix(encoded, "pbkdf2_sha256$") {
		return Verification{Valid: verifyPBKDF2(password, encoded), NeedsRehash: true}
	}
	m := phc.FindStringSubmatch(encoded)
	if m == nil {
		return Verification{}
	}
	mem, err1 := strconv.ParseUint(m[1], 10, 32)
	iter, err2 := strconv.ParseUint(m[2], 10, 32)
	par, err3 := strconv.ParseUint(m[3], 10, 8)
	salt, err4 := b64.DecodeString(m[4])
	want, err5 := b64.DecodeString(m[5])
	switch {
	case err1 != nil || err2 != nil || err3 != nil || err4 != nil || err5 != nil,
		par < 1 || mem < 8*par || mem > 4*1024*1024 || iter < 1 || iter > 100,
		len(want) < 4 || len(want) > 1024 || len(salt) < 8:
		return Verification{}
	}
	tag := argon2.IDKey([]byte(password), salt, uint32(iter), uint32(mem), uint8(par), uint32(len(want)))
	p := h.params
	return Verification{
		Valid:       subtle.ConstantTimeCompare(tag, want) == 1,
		NeedsRehash: uint32(mem) != p.MemoryKiB || uint32(iter) != p.Iterations || uint8(par) != p.Parallelism,
	}
}

// verifyPBKDF2 checks Django's pbkdf2_sha256$<iterations>$<salt>$<base64 hash>.
func verifyPBKDF2(password, encoded string) bool {
	parts := strings.Split(encoded, "$")
	if len(parts) != 4 {
		return false
	}
	iterations, err := strconv.Atoi(parts[1])
	if err != nil || iterations < 1 || iterations > 100_000_000 {
		return false
	}
	want, err := base64.StdEncoding.DecodeString(parts[3])
	if err != nil || len(want) != sha256.Size {
		return false
	}
	got, err := pbkdf2.Key(sha256.New, password, []byte(parts[2]), iterations, len(want))
	return err == nil && subtle.ConstantTimeCompare(got, want) == 1
}
