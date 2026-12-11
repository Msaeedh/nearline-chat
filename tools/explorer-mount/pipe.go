package main

import (
	"bufio"
	"encoding/json"
	"errors"
	"io"
	"strings"
	"sync"
	"time"
	"unicode"
)

const maxRead = 20 * 1024

type request struct {
	Action string `json:"action"`
	Path   string `json:"path"`
	Offset *int64 `json:"offset,omitempty"`
	Count  int    `json:"count,omitempty"`
	Data   []byte `json:"data,omitempty"`
}

type entry struct {
	Name      string `json:"name"`
	Directory bool   `json:"directory"`
	Size      int64  `json:"size"`
}

type reply struct {
	CreateFiles bool `json:"createFiles"`
	entry
	OK   bool    `json:"ok"`
	Rows []entry `json:"rows"`
	Next *int64  `json:"nextOffset"`
	Data []byte  `json:"data"`
}

type pipe struct {
	mu      sync.Mutex
	out     *json.Encoder
	lines   chan []byte
	stop    chan struct{}
	once    sync.Once
	timeout time.Duration
}

func newPipe(in io.Reader, out io.Writer, timeout time.Duration) *pipe {
	p := &pipe{out: json.NewEncoder(out), lines: make(chan []byte), stop: make(chan struct{}), timeout: timeout}
	go func() {
		defer p.close()
		s := bufio.NewScanner(in)
		s.Buffer(make([]byte, 4096), 64*1024)
		for s.Scan() {
			b := append([]byte(nil), s.Bytes()...)
			select {
			case p.lines <- b:
			case <-p.stop:
				return
			}
		}
	}()
	return p
}

func (p *pipe) close() { p.once.Do(func() { close(p.stop) }) }

func (p *pipe) notify(event string) error {
	p.mu.Lock()
	defer p.mu.Unlock()
	sent := make(chan error, 1)
	go func() { sent <- p.out.Encode(map[string]string{"event": event}) }()
	timer := time.NewTimer(p.timeout)
	defer timer.Stop()
	select {
	case err := <-sent:
		if err != nil {
			p.close()
		}
		return err
	case <-timer.C:
		p.close()
		return errors.New("parent did not accept the event before the deadline")
	case <-p.stop:
		return io.ErrClosedPipe
	}
}

func (p *pipe) call(q request) (reply, error) {
	p.mu.Lock()
	defer p.mu.Unlock()
	var result reply
	select {
	case <-p.stop:
		return result, io.ErrClosedPipe
	default:
	}
	timer := time.NewTimer(p.timeout)
	defer timer.Stop()
	// The parent can vanish or stop reading; a blocked write cannot hold the
	// filesystem open after the request deadline.
	sent := make(chan error, 1)
	go func() { sent <- p.out.Encode(q) }()
	select {
	case err := <-sent:
		if err != nil {
			p.close()
			return result, err
		}
	case <-timer.C:
		p.close()
		return result, errors.New("parent did not accept the request before the deadline")
	case <-p.stop:
		return result, io.ErrClosedPipe
	}
	select {
	case data := <-p.lines:
		if err := json.Unmarshal(data, &result); err != nil {
			p.close()
			return result, err
		}
		return result, nil
	case <-timer.C:
		p.close()
		return result, errors.New("parent did not reply before the deadline")
	case <-p.stop:
		return result, io.ErrClosedPipe
	}
}

func validName(s string) bool {
	if s == "" || strings.TrimSpace(s) != s || strings.HasSuffix(s, ".") || len([]rune(s)) > 180 {
		return false
	}
	for _, c := range s {
		if unicode.IsControl(c) || strings.ContainsRune("/\\:<>|?*\"", c) {
			return false
		}
	}
	base := strings.ToUpper(strings.SplitN(s, ".", 2)[0])
	switch base {
	case "CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$":
		return false
	}
	if strings.HasPrefix(base, "COM") || strings.HasPrefix(base, "LPT") {
		switch base[3:] {
		case "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "¹", "²", "³":
			return false
		}
	}
	return true
}

func wirePath(s string) (string, bool) {
	if s == "/" {
		return "", true
	}
	if !strings.HasPrefix(s, "/") || len(s) > 4096 {
		return "", false
	}
	p := strings.TrimPrefix(s, "/")
	parts := strings.Split(p, "/")
	if len(parts) > 24 {
		return "", false
	}
	for _, name := range parts {
		if !validName(name) {
			return "", false
		}
	}
	return p, true
}
