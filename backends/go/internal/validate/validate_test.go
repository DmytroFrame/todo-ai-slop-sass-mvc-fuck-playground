package validate

import (
	"strings"
	"testing"
)

func TestEmail(t *testing.T) {
	good := map[string]string{
		"  Alice@Example.COM ": "alice@example.com",
		"a@b.co":               "a@b.co",
		"олена@приклад.укр":    "олена@приклад.укр",
	}
	for in, want := range good {
		if got, problem := Email(in); problem != "" || got != want {
			t.Errorf("Email(%q) = %q, %q; want %q", in, got, problem, want)
		}
	}
	for _, in := range []string{
		"", "ab", "bad", "@example.com", "a@@example.com", "a@b@example.com", "a@example", "a@example.",
		"a@.example.com", "a@example..com", "a b@example.com", "a<b@example.com", "a@exa;mple.com",
		"a\x00@example.com", "a@example.com\u0085x", strings.Repeat("a", 250) + "@b.co",
	} {
		if _, problem := Email(in); problem != "Enter a valid email address." {
			t.Errorf("Email(%q) accepted", in)
		}
	}
}

func TestPassword(t *testing.T) {
	cases := map[string]string{
		"Sup3r-secret-pass":       "",
		"short":                   "Password must contain at least 8 characters.",
		"12345678901":             "Password can't be entirely numeric.",
		"PassWord":                "This password is too common.",
		"xxalicexx99":             "Password is too similar to the email address.",
		strings.Repeat("x", 1025): "Password is too long.",
		"ïïïïïïïï":                "", // 8 code points (16 bytes)
	}
	for in, want := range cases {
		if got := Password(in, "alice@example.com"); got != want {
			t.Errorf("Password(%q) = %q, want %q", in, got, want)
		}
	}
	if got := Password("alice@example.com", "alice@example.com"); got == "" {
		t.Error("the email itself was accepted as a password")
	}
	if got := Password("xxbobxx99", "bob@example.com"); got != "" {
		t.Errorf("short local parts are not checked: %q", got)
	}
	if got := Password("1234567", ""); got != "Password must contain at least 8 characters." {
		t.Error(got)
	}
}

func TestDate(t *testing.T) {
	for _, s := range []string{"2024-02-29", "2000-02-29", "2030-01-01", "0001-12-31"} {
		if !Date(s) {
			t.Errorf("Date(%q) rejected", s)
		}
	}
	for _, s := range []string{"2023-02-29", "1900-02-29", "2023-02-30", "2024-1-01", "2024-13-01", "2024-00-10",
		"2024-01-00", "0000-01-01", "2024-01-32", "2024/01/01", "2024-01-01T00", "+024-01-01", ""} {
		if Date(s) {
			t.Errorf("Date(%q) accepted", s)
		}
	}
}

func TestLenCountsCodePoints(t *testing.T) {
	if Len("Купити 🥛") != 8 {
		t.Fatal(Len("Купити 🥛"))
	}
}
