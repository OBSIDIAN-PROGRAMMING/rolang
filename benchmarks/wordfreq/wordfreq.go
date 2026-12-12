// wordfreq.go -- word frequency counter in Go.
// bufio.Scanner (ScanWords) + map[string]int64 aggregation.
// Same output as the other versions.
package main

import (
	"bufio"
	"crypto/sha256"
	"fmt"
	"os"
	"strings"
)

var vocab = []string{"request", "completed", "failed", "timeout", "retry", "queue", "cache", "miss", "hit", "slow", "upstream", "db", "lock", "token", "session", "payment", "invoice", "delivery", "worker", "job", "batch", "index", "query", "connection", "gateway", "auth", "user", "profile", "media", "static", "asset", "config", "deploy", "health", "check", "packet"}

func main() {
	path := "/tmp/opencode/words.log"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	f, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer f.Close()
	counts := make(map[string]int64)
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 1024*1024)
	sc.Split(bufio.ScanWords)
	for sc.Scan() {
		counts[sc.Text()]++
	}
	var out strings.Builder
	for _, w := range vocab {
		fmt.Fprintf(&out, "%s=%d\n", w, counts[w])
	}
	fmt.Print(out.String())
	fmt.Printf("sha256=%x\n", sha256.Sum256([]byte(out.String())))
}
