// ndjson.go -- NDJSON action aggregation in Go.
// bufio.Scanner + encoding/json Unmarshal per line.
// Same output as the other versions.
package main

import (
	"bufio"
	"crypto/sha256"
	"encoding/json"
	"fmt"
	"os"
	"strings"
)

type Event struct {
	ID     int64  `json:"id"`
	User   string `json:"user"`
	Action string `json:"action"`
	Value  int64  `json:"value"`
}

var names = []string{"login", "logout", "click", "view", "buy", "refund", "ship", "support"}
var order = [8]int64{4, 2, 0, 1, 5, 6, 7, 3}

func main() {
	path := "/tmp/opencode/events.jsonl"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	f, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer f.Close()
	var agg [8][2]int64
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 1024*1024)
	for sc.Scan() {
		var ev Event
		if err := json.Unmarshal(sc.Bytes(), &ev); err != nil {
			continue
		}
		if ev.Action == "" {
			continue
		}
		aid := -1
		for i, nm := range names {
			if ev.Action == nm {
				aid = i
				break
			}
		}
		if aid < 0 {
			continue
		}
		agg[aid][0]++
		agg[aid][1] += ev.Value
	}
	var out strings.Builder
	for _, aid := range order {
		fmt.Fprintf(&out, "action=%s count=%d sum=%d\n", names[aid], agg[aid][0], agg[aid][1])
	}
	fmt.Print(out.String())
	fmt.Printf("sha256=%x\n", sha256.Sum256([]byte(out.String())))
}
