// Package validate holds the input rules shared by the modules (spec/README.md §3).
// Lengths count Unicode code points.
package validate

import (
	"strings"
	"unicode"
	"unicode/utf8"
)

// Len is the length in code points.
func Len(s string) int { return utf8.RuneCountInString(s) }

var commonPasswords = map[string]bool{
	"password": true, "password1": true, "password123": true, "12345678": true, "123456789": true,
	"1234567890": true, "qwerty123": true, "qwertyuiop": true, "iloveyou": true, "11111111": true,
	"abc12345": true, "letmein1": true, "welcome1": true, "admin123": true, "passw0rd": true,
	"sunshine": true, "football": true, "baseball": true,
}

const invalidEmail = "Enter a valid email address."

func forbiddenInEmail(r rune) bool {
	return unicode.IsSpace(r) || unicode.IsControl(r) || strings.ContainsRune(`<>()[]\,;:"`, r)
}

// NormalizeEmail trims and lowercases an address.
func NormalizeEmail(raw string) string { return strings.ToLower(strings.TrimSpace(raw)) }

// Email returns the normalized address, or an error message.
func Email(raw string) (string, string) {
	v := NormalizeEmail(raw)
	if n := Len(v); n < 3 || n > 254 || strings.IndexFunc(v, forbiddenInEmail) >= 0 {
		return "", invalidEmail
	}
	at := strings.IndexByte(v, '@')
	if at <= 0 || strings.IndexByte(v[at+1:], '@') >= 0 {
		return "", invalidEmail
	}
	domain := v[at+1:]
	dot := strings.LastIndexByte(domain, '.')
	// A dot in the domain, no empty labels: none at either end, no "..".
	if strings.Contains(domain, "..") || dot <= 0 || dot == len(domain)-1 || domain[0] == '.' {
		return "", invalidEmail
	}
	return v, ""
}

func allDigits(s string) bool {
	for _, r := range s {
		if r < '0' || r > '9' {
			return false
		}
	}
	return s != ""
}

// Password returns an error message, or "" when the password is acceptable.
// address may be "" (no similarity check).
func Password(value, address string) string {
	n := Len(value)
	switch {
	case n < 8:
		return "Password must contain at least 8 characters."
	case n > 1024:
		return "Password is too long."
	case allDigits(value):
		return "Password can't be entirely numeric."
	case commonPasswords[strings.ToLower(value)]:
		return "This password is too common."
	}
	if address != "" {
		addr := strings.ToLower(address)
		local := addr
		if at := strings.IndexByte(addr, '@'); at >= 0 {
			local = addr[:at]
		}
		lower := strings.ToLower(value)
		if (Len(local) >= 4 && strings.Contains(lower, local)) || lower == addr {
			return "Password is too similar to the email address."
		}
	}
	return ""
}

// Date reports a strict YYYY-MM-DD with a real calendar date.
func Date(s string) bool {
	if len(s) != 10 || s[4] != '-' || s[7] != '-' {
		return false
	}
	num := func(part string) int {
		n := 0
		for i := 0; i < len(part); i++ {
			if part[i] < '0' || part[i] > '9' {
				return -1
			}
			n = n*10 + int(part[i]-'0')
		}
		return n
	}
	y, m, d := num(s[:4]), num(s[5:7]), num(s[8:])
	if y < 1 || m < 1 || m > 12 || d < 1 {
		return false
	}
	days := [12]int{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}[m-1]
	if m == 2 && (y%4 == 0 && y%100 != 0 || y%400 == 0) {
		days = 29
	}
	return d <= days
}
