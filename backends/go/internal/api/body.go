package api

import (
	"bytes"
	"encoding/json"
	"strings"
)

// Body is a strict JSON request body, like the other backends: an empty body is {},
// any other body must be a JSON object sent as application/json, and unknown keys fail.
type Body struct {
	keys   []string // in document order
	values map[string]json.RawMessage
}

// ParseBody applies those rules to the raw request body.
func ParseBody(raw []byte, contentType string) (*Body, error) {
	b := &Body{values: map[string]json.RawMessage{}}
	if len(raw) == 0 {
		return b, nil
	}
	if !strings.HasPrefix(strings.ToLower(contentType), "application/json") {
		return nil, NewError(415, "Content-Type must be application/json.")
	}
	if !json.Valid(raw) {
		return nil, NewError(400, "Request body must be valid JSON.")
	}
	if t := bytes.TrimLeft(raw, " \t\r\n"); len(t) == 0 || t[0] != '{' {
		return nil, NewError(400, "Request body must be a JSON object.")
	}
	dec := json.NewDecoder(bytes.NewReader(raw))
	if _, err := dec.Token(); err != nil { // {
		return nil, NewError(400, "Request body must be valid JSON.")
	}
	for dec.More() {
		tok, err := dec.Token()
		if err != nil {
			return nil, NewError(400, "Request body must be valid JSON.")
		}
		key, _ := tok.(string)
		var v json.RawMessage
		if err := dec.Decode(&v); err != nil {
			return nil, NewError(400, "Request body must be valid JSON.")
		}
		if _, seen := b.values[key]; !seen {
			b.keys = append(b.keys, key)
		}
		b.values[key] = v // a repeated key: the last one wins, as in JavaScript
	}
	return b, nil
}

// Allow rejects keys outside allowed.
func (b *Body) Allow(allowed ...string) error {
	var unknown []string
	for _, k := range b.keys {
		ok := false
		for _, a := range allowed {
			if k == a {
				ok = true
				break
			}
		}
		if !ok {
			unknown = append(unknown, k)
		}
	}
	if len(unknown) > 0 {
		return &Error{Status: 400, Message: "Unknown fields.", Fields: unknown}
	}
	return nil
}

// Has reports whether key is present (even as null).
func (b *Body) Has(key string) bool {
	_, ok := b.values[key]
	return ok
}

// Kind of a JSON value present in the body.
type Kind byte

const (
	Absent Kind = iota
	Null
	String
	Bool
	Number
	Other // object or array
)

// Kind returns the type of key's value.
func (b *Body) Kind(key string) Kind {
	v, ok := b.values[key]
	if !ok {
		return Absent
	}
	switch v[0] {
	case 'n':
		return Null
	case '"':
		return String
	case 't', 'f':
		return Bool
	case '{', '[':
		return Other
	}
	return Number
}

// StringValue decodes key as a string; ok is false when it is not one.
func (b *Body) StringValue(key string) (string, bool) {
	if b.Kind(key) != String {
		return "", false
	}
	var s string
	if json.Unmarshal(b.values[key], &s) != nil {
		return "", false
	}
	return s, true
}

// BoolValue decodes key as a boolean; ok is false when it is not one.
func (b *Body) BoolValue(key string) (value, ok bool) {
	if b.Kind(key) != Bool {
		return false, false
	}
	return b.values[key][0] == 't', true
}

// Str is an optional string field; present is false when it is absent or null.
func (b *Body) Str(key string) (value string, present bool, err error) {
	switch b.Kind(key) {
	case Absent, Null:
		return "", false, nil
	}
	s, ok := b.StringValue(key)
	if !ok {
		return "", false, Field(key, "Must be a string.")
	}
	if strings.IndexByte(s, 0) >= 0 {
		return "", false, Field(key, "Null characters are not allowed.")
	}
	return s, true, nil
}

// RequiredStr is a string field that must be present.
func (b *Body) RequiredStr(key string) (string, error) {
	s, present, err := b.Str(key)
	if err != nil {
		return "", err
	}
	if !present {
		return "", Field(key, "This field is required.")
	}
	return s, nil
}
