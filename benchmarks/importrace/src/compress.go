package main

import (
	"bytes"
	"compress/zlib"
	"encoding/base64"
	"fmt"
	"io"
)

func main() {
	msg := bytes.Repeat([]byte("hello hello hello, compressible world! "), 200)
	var ok, t int64
	for i := 0; i < 8000; i++ {
		var buf bytes.Buffer
		w := zlib.NewWriter(&buf)
		w.Write(msg)
		w.Close()
		enc := base64.StdEncoding.EncodeToString(buf.Bytes())
		raw, _ := base64.StdEncoding.DecodeString(enc)
		r, _ := zlib.NewReader(bytes.NewReader(raw))
		back, _ := io.ReadAll(r)
		r.Close()
		t += int64(len(back))
		if bytes.Equal(back, msg) {
			ok++
		}
	}
	fmt.Printf("ok=%d t=%d\n", ok, t)
}
