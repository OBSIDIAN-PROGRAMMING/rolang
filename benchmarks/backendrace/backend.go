// backend.go -- the BackendRace service in Go (net/http stdlib).
// Same routes as backend.c. Usage: go run backend.go <port>
package main

import (
	"io"
	"net/http"
	"os"
	"strings"
)

func reply(w http.ResponseWriter, ct, body string) {
	w.Header().Set("Content-Type", ct)
	io.WriteString(w, body)
}

func main() {
	port := "18081"
	if len(os.Args) > 1 {
		port = os.Args[1]
	}
	mux := http.NewServeMux()
	mux.HandleFunc("GET /health", func(w http.ResponseWriter, r *http.Request) {
		reply(w, "application/json", `{"status":"ok"}`)
	})
	mux.HandleFunc("GET /users/{id}", func(w http.ResponseWriter, r *http.Request) {
		id := r.PathValue("id")
		reply(w, "application/json", `{"id":"`+id+`","name":"user-`+id+`"}`)
	})
	mux.HandleFunc("POST /echo", func(w http.ResponseWriter, r *http.Request) {
		b, _ := io.ReadAll(r.Body)
		w.Header().Set("Content-Type", "application/json")
		w.Write(b)
	})
	mux.HandleFunc("GET /fast", func(w http.ResponseWriter, r *http.Request) {
		reply(w, "text/plain", "ok")
	})
	_ = strings.TrimSpace
	srv := &http.Server{Addr: ":" + port, Handler: mux}
	srv.ListenAndServe()
}
