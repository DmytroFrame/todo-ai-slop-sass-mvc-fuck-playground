// Package api holds what every module's handlers share: JSON errors, strict JSON
// bodies, path and query parameters, and the request wrapper handlers receive.
package api

import (
	"encoding/json"
	"strconv"
)

// Error is a JSON error response: {"error": "...", "code": "...", "fields": ...}
// (spec/api/openapi.yaml, Error). Handlers return it as their error.
type Error struct {
	Status  int
	Message string
	Code    string
	Fields  any // map[string][]string, or []string for unknown fields
	Allowed []string
	Headers [][2]string
	// Close asks the server to close the connection after the response (protocol errors).
	Close bool
}

func (e *Error) Error() string { return strconv.Itoa(e.Status) + " " + e.Message }

// NewError returns an error response with a status, a message and an optional code.
func NewError(status int, message string, code ...string) *Error {
	e := &Error{Status: status, Message: message}
	if len(code) > 0 {
		e.Code = code[0]
	}
	return e
}

// Header adds a response header.
func (e *Error) Header(name, value string) *Error {
	e.Headers = append(e.Headers, [2]string{name, value})
	return e
}

// WithStatus returns a copy with another status.
func (e *Error) WithStatus(status int) *Error {
	c := *e
	c.Status = status
	return &c
}

// Body is the JSON document of the error.
func (e *Error) Body() []byte {
	body := struct {
		Error   string   `json:"error"`
		Code    string   `json:"code,omitempty"`
		Fields  any      `json:"fields,omitempty"`
		Allowed []string `json:"allowed,omitempty"`
	}{e.Message, e.Code, e.Fields, e.Allowed}
	out, _ := json.Marshal(body)
	return out
}

// NotFound is the 404 of unknown paths and of rows the caller can't see.
func NotFound() *Error { return NewError(404, "Not found.") }

// Unauthorized is a 401 with WWW-Authenticate: Bearer.
func Unauthorized() *Error {
	return NewError(401, "Invalid or missing access token.").Header("WWW-Authenticate", "Bearer")
}

// Internal hides the details of an unexpected failure.
func Internal() *Error { return NewError(500, "Internal server error.") }

// Field is a 400 with one field's error.
func Field(field, message string) *Error {
	return (&FieldErrors{}).Add(field, message).Err()
}

// FieldErrors collects validation errors of several fields, reported together.
type FieldErrors struct {
	fields map[string][]string
}

// Add records a message for field.
func (f *FieldErrors) Add(field, message string) *FieldErrors {
	if f.fields == nil {
		f.fields = map[string][]string{}
	}
	f.fields[field] = append(f.fields[field], message)
	return f
}

// Has reports whether field already failed.
func (f *FieldErrors) Has(field string) bool {
	_, ok := f.fields[field]
	return ok
}

// Err is the 400 response with every field's errors.
func (f *FieldErrors) Err() *Error {
	return &Error{Status: 400, Message: "Invalid data.", Fields: f.fields}
}

// Check returns the error when any field failed, else nil.
func (f *FieldErrors) Check() error {
	if len(f.fields) > 0 {
		return f.Err()
	}
	return nil
}
