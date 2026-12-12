// sha256stream.go -- parallel-block SHA-256 in Go.
// Splits the file into 1 MiB blocks, SHA-256s each block
// sequentially, then SHA-256s the concatenated block hexes.
// Same output as the other versions.
package main

import (
	"crypto/sha256"
	"encoding/hex"
	"fmt"
	"os"
	"strings"
)

func main() {
	path := "/tmp/opencode/sha_input.bin"
	if len(os.Args) > 1 {
		path = os.Args[1]
	}
	data, err := os.ReadFile(path)
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	const bs = 1048576
	blocks := (len(data) + bs - 1) / bs
	var sb strings.Builder
	for start := 0; start < len(data); start += bs {
		end := start + bs
		if end > len(data) {
			end = len(data)
		}
		sum := sha256.Sum256(data[start:end])
		sb.WriteString(hex.EncodeToString(sum[:]))
	}
	combined := sha256.Sum256([]byte(sb.String()))
	fmt.Printf("blocks=%d sha256=%x\n", blocks, combined)
}
