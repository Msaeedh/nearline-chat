package main

import (
	"bufio"
	"encoding/json"
	"io"
	"strings"
	"testing"
	"time"
)

func TestPipe(t *testing.T) {
	fromWorker, workerOut := io.Pipe()
	workerIn, toWorker := io.Pipe()
	defer workerOut.Close()
	defer fromWorker.Close()
	defer workerIn.Close()
	defer toWorker.Close()
	p := newPipe(workerIn, workerOut, time.Second)
	defer p.close()
	go func() {
		scanner := bufio.NewScanner(fromWorker)
		if !scanner.Scan() {
			return
		}
		var q request
		if json.Unmarshal(scanner.Bytes(), &q) != nil || q.Path != "0/A.txt" || q.Offset == nil || *q.Offset != 5 {
			return
		}
		_, _ = io.WriteString(toWorker, "{\"ok\":true,\"data\":\"aGk=\"}\n")
	}()
	off := int64(5)
	r, err := p.call(request{Action: "explorer-read", Path: "0/A.txt", Offset: &off, Count: 2})
	if err != nil || !r.OK || string(r.Data) != "hi" {
		t.Fatalf("reply=%+v err=%v", r, err)
	}
}
func TestTimeoutDoesNotReuseStream(t *testing.T) {
	in, peer := io.Pipe()
	defer peer.Close()
	defer in.Close()
	p := newPipe(in, io.Discard, 10*time.Millisecond)
	if _, err := p.call(request{Action: "explorer-stat"}); err == nil {
		t.Fatal("missing deadline failure")
	}
	if _, err := p.call(request{Action: "explorer-stat"}); err != io.ErrClosedPipe {
		t.Fatal(err)
	}
}
func TestWirePath(t *testing.T) {
	for _, path := range []string{"/", "/0/Phone Documents", "/0/اسناد/file"} {
		if actual, ok := wirePath(path); !ok || actual != strings.TrimPrefix(path, "/") {
			t.Fatal(path, actual)
		}
	}
	for _, path := range []string{"0", "/0//x", "/0/..", "/0/x.", "/0/Aux.TXT", "/0/LPT¹", "/0/C:\\Windows", "/0/file:stream"} {
		if _, ok := wirePath(path); ok {
			t.Fatal(path)
		}
	}
}
