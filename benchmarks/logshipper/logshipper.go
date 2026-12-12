// logshipper.go -- event shipper in Go (standard library).
// Validates CSV lines, keeps the last valid record per id
// (ids arrive in groups), emits deduped JSONL + SHA-256.
// Same output as the other versions.
package main

import (
	"bufio"
	"crypto/sha256"
	"fmt"
	"os"
	"strconv"
	"strings"
)

func allDigits(s string) bool {
	if s == "" {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return true
}

func main() {
	path := "/tmp/opencode/events.csv"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	f, err := os.Open(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	defer f.Close()
	out := bufio.NewWriter(os.Stdout)
	h := sha256.New()
	emit := func(id, ts int64, user, action string, val int64) {
		line := fmt.Sprintf("{\"id\":%d,\"ts\":%d,\"user\":\"%s\",\"action\":\"%s\",\"value\":%d}\n",
			id, ts, user, action, val)
		out.WriteString(line)
		h.Write([]byte(line))
	}
	var pid, pts, pval int64
	var puser, paction string
	have := false
	sc := bufio.NewScanner(f)
	sc.Buffer(make([]byte, 64*1024), 1024*1024)
	for sc.Scan() {
		line := sc.Text()
		if line == "" {
			continue
		}
		parts := strings.Split(line, ",")
		if len(parts) != 5 {
			continue
		}
		empty := false
		for _, p := range parts {
			if p == "" {
				empty = true
			}
		}
		if empty || !allDigits(parts[0]) || !allDigits(parts[1]) || !allDigits(parts[4]) {
			continue
		}
		id, _ := strconv.ParseInt(parts[0], 10, 64)
		ts, _ := strconv.ParseInt(parts[1], 10, 64)
		val, _ := strconv.ParseInt(parts[4], 10, 64)
		if have && id != pid {
			emit(pid, pts, puser, paction, pval)
		}
		have = true
		pid, pts, puser, paction, pval = id, ts, parts[2], parts[3], val
	}
	if have {
		emit(pid, pts, puser, paction, pval)
	}
	out.Flush()
	fmt.Printf("sha256=%x\n", h.Sum(nil))
}
