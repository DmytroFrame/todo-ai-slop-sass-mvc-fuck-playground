package api

import (
	"errors"
	"reflect"
	"testing"
)

func status(err error) int {
	var e *Error
	if errors.As(err, &e) {
		return e.Status
	}
	return 0
}

func TestParseBody(t *testing.T) {
	if b, err := ParseBody(nil, ""); err != nil || len(b.keys) != 0 {
		t.Fatal("an empty body is {}")
	}
	for raw, want := range map[string]int{"{nope": 400, "[]": 400, "null": 400, `"x"`: 400} {
		if _, err := ParseBody([]byte(raw), "application/json"); status(err) != want {
			t.Errorf("%s: status %d, want %d", raw, status(err), want)
		}
	}
	if _, err := ParseBody([]byte("{}"), "text/plain"); status(err) != 415 {
		t.Error("text/plain must be 415")
	}
	if _, err := ParseBody([]byte("{}"), "application/json; charset=utf-8"); err != nil {
		t.Error(err)
	}
}

func TestBodyFields(t *testing.T) {
	b, err := ParseBody([]byte(`{"b":1,"a":"x\u0000","c":null,"d":"ok","e":true,"z":[1]}`), "application/json")
	if err != nil {
		t.Fatal(err)
	}
	var e *Error
	if err := b.Allow("a", "c", "d", "e"); !errors.As(err, &e) || !reflect.DeepEqual(e.Fields, []string{"b", "z"}) {
		t.Fatalf("unknown fields: %v", err)
	}
	if _, err := b.RequiredStr("a"); status(err) != 400 {
		t.Error("NUL characters must be rejected")
	}
	if _, present, err := b.Str("c"); present || err != nil {
		t.Error("null is absent for Str")
	}
	if _, err := b.RequiredStr("c"); status(err) != 400 {
		t.Error("null is missing for RequiredStr")
	}
	if _, err := b.RequiredStr("b"); status(err) != 400 {
		t.Error("a number is not a string")
	}
	if s, err := b.RequiredStr("d"); s != "ok" || err != nil {
		t.Error(s, err)
	}
	if v, ok := b.BoolValue("e"); !v || !ok {
		t.Error("bool")
	}
	if b.Kind("z") != Other || b.Kind("missing") != Absent || b.Kind("b") != Number {
		t.Error("kinds")
	}
}

func TestLikePattern(t *testing.T) {
	if got := LikePattern(`100% sure_thing\`); got != `%100\% sure\_thing\\%` {
		t.Fatal(got)
	}
}

func TestParseID(t *testing.T) {
	for _, raw := range []string{"", "0", "-1", "abc", "1e3", "1234567890123456789"} {
		if _, err := ParseID(raw); status(err) != 404 {
			t.Errorf("ParseID(%q) accepted", raw)
		}
	}
	if id, err := ParseID("42"); id != 42 || err != nil {
		t.Fatal(id, err)
	}
}
