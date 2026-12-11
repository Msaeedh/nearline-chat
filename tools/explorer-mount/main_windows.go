package main

import (
	"fmt"
	"os"
	"strings"
	"sync"
	"syscall"
	"time"

	"github.com/winfsp/cgofuse/fuse"
)

type filesystem struct {
	fuse.FileSystemBase
	p           *pipe
	writable    bool
	writerMu    sync.Mutex
	writePath   string
	writeFailed bool
}

func (f *filesystem) Init() {
	_ = f.p.notify("mount-ready")
}

func (f *filesystem) attributes(e entry) fuse.Stat_t {
	rights := uint32(0444)
	if f.writable {
		rights = 0666
	}

	if e.Directory {
		return fuse.Stat_t{Mode: fuse.S_IFDIR | (rights | 0111), Nlink: 2}
	}
	return fuse.Stat_t{Mode: fuse.S_IFREG | rights, Nlink: 1, Size: e.Size}
}

func (f *filesystem) lookup(path string) (reply, int) {
	p, valid := wirePath(path)
	if !valid {
		return reply{}, -fuse.ENOENT
	}
	r, err := f.p.call(request{Action: "explorer-stat", Path: p})
	if err != nil {
		return r, -fuse.EIO
	}
	if !r.OK {
		return r, -fuse.ENOENT
	}
	if !r.Directory && r.Size < 0 {
		return r, -fuse.EIO
	}
	return r, 0
}

func (f *filesystem) Getattr(path string, stat *fuse.Stat_t, _ uint64) int {
	r, result := f.lookup(path)
	if result == 0 {
		*stat = f.attributes(r.entry)
	}
	return result
}
func (f *filesystem) Open(path string, flags int) (int, uint64) {
	if flags&(fuse.O_WRONLY|fuse.O_RDWR|fuse.O_TRUNC) != 0 {
		return -fuse.EROFS, 0
	}
	r, result := f.lookup(path)
	if result == 0 && r.Directory {
		return -fuse.EISDIR, 0
	}
	return result, 0
}
func (f *filesystem) Opendir(path string) (int, uint64) {
	r, result := f.lookup(path)
	if result == 0 && !r.Directory {
		return -fuse.ENOTDIR, 0
	}
	return result, 0
}

func (f *filesystem) Readdir(path string, fill func(string, *fuse.Stat_t, int64) bool, _ int64, _ uint64) int {
	p, valid := wirePath(path)
	if !valid {
		return -fuse.ENOENT
	}
	var offset int64
	rows := make([]entry, 0, 48)
	names := make(map[string]int)
	for {
		r, err := f.p.call(request{Action: "explorer-list", Path: p, Offset: &offset})
		if err != nil || !r.OK || r.Next == nil || len(r.Rows) > 48 {
			return -fuse.EIO
		}
		for _, row := range r.Rows {
			if validName(row.Name) && (row.Directory || row.Size >= 0) {
				rows = append(rows, row)
				names[strings.ToUpper(row.Name)]++
			}
		}
		if *r.Next == -1 {
			break
		}
		if *r.Next <= offset || *r.Next != offset+int64(len(r.Rows)) || *r.Next > 100000 {
			return -fuse.EIO
		}
		offset = *r.Next
	}
	if !fill(".", nil, 0) || !fill("..", nil, 0) {
		return 0
	}
	for _, row := range rows {
		if names[strings.ToUpper(row.Name)] != 1 {
			continue
		}
		st := f.attributes(row)
		if !fill(row.Name, &st, 0) {
			break
		}
	}
	return 0
}

func (f *filesystem) Read(path string, buf []byte, off int64, _ uint64) int {
	p, valid := wirePath(path)
	if !valid || p == "" || off < 0 {
		return -fuse.EINVAL
	}
	n := 0
	for n < len(buf) {
		count := min(maxRead, len(buf)-n)
		offset := off + int64(n)
		r, err := f.p.call(request{Action: "explorer-read", Path: p, Offset: &offset, Count: count})
		if err != nil || !r.OK || len(r.Data) > count {
			return -fuse.EIO
		}
		n += copy(buf[n:], r.Data)
		if len(r.Data) < count {
			break
		}
	}
	return n
}

// Only new files are writable in this candidate. Existing files are never
// truncated, opened for writing, or replaced by an Explorer write operation.
func (f *filesystem) operation(action, path string, offset *int64, data []byte) int {
	r, err := f.p.call(request{Action: action, Path: path, Offset: offset, Data: data})
	if err != nil {
		return -fuse.EIO
	}
	if !r.OK {
		return -fuse.EACCES
	}
	return 0
}

func (f *filesystem) Create(path string, _ int, _ uint32) (int, uint64) {
	if !f.writable {
		return -fuse.EROFS, 0
	}
	p, valid := wirePath(path)
	if !valid || !strings.Contains(p, "/") {
		return -fuse.EINVAL, 0
	}
	f.writerMu.Lock()
	defer f.writerMu.Unlock()
	if f.writePath != "" {
		return -fuse.EBUSY, 0
	}
	if result := f.operation("explorer-create", p, nil, nil); result != 0 {
		return result, 0
	}
	f.writePath, f.writeFailed = p, false
	return 0, 1
}

func (f *filesystem) Write(path string, data []byte, off int64, handle uint64) int {
	p, valid := wirePath(path)
	f.writerMu.Lock()
	defer f.writerMu.Unlock()
	if !valid || off < 0 || !f.writable || handle != 1 || p != f.writePath || f.writeFailed {
		return -fuse.EACCES
	}
	written := 0
	for written < len(data) {
		end := min(len(data), written+maxRead)
		offset := off + int64(written)
		if result := f.operation("explorer-write", p, &offset, data[written:end]); result != 0 {
			f.writeFailed = true
			return result
		}
		written = end
	}
	return written
}

func (f *filesystem) Truncate(path string, size int64, handle uint64) int {
	p, valid := wirePath(path)
	f.writerMu.Lock()
	defer f.writerMu.Unlock()
	if !valid || size < 0 || !f.writable || handle != 1 || p != f.writePath || f.writeFailed {
		return -fuse.EACCES
	}
	result := f.operation("explorer-resize", p, &size, nil)
	f.writeFailed = result != 0
	return result
}

func (f *filesystem) Flush(path string, handle uint64) int {
	if handle != 1 {
		return 0
	}
	p, valid := wirePath(path)
	f.writerMu.Lock()
	defer f.writerMu.Unlock()
	if !valid || p != f.writePath || f.writeFailed {
		return -fuse.EIO
	}
	result := f.operation("explorer-sync", p, nil, nil)
	f.writeFailed = result != 0
	return result
}
func (f *filesystem) Fsync(path string, _ bool, handle uint64) int { return f.Flush(path, handle) }

func (f *filesystem) Release(path string, handle uint64) int {
	if handle != 1 {
		return 0
	}
	p, valid := wirePath(path)
	f.writerMu.Lock()
	defer f.writerMu.Unlock()
	if !valid || p != f.writePath {
		return -fuse.EIO
	}
	action := "explorer-finish"
	if f.writeFailed {
		action = "explorer-abort"
	}
	result := f.operation(action, p, nil, nil)
	if action == "explorer-finish" && result != 0 {
		_ = f.operation("explorer-abort", p, nil, nil)
	}
	if f.writeFailed || result != 0 {
		// WinFsp may not propagate Release's error back to Explorer. Always
		// relay a user-visible error to the controlling Nearline app as well.
		_ = f.p.notify("write-failed")
		if result == 0 {
			result = -fuse.EIO
		}
	}
	f.writePath = ""
	return result
}

func (*filesystem) Releasedir(string, uint64) int { return 0 }

func run() (status int) {
	defer func() {
		if recover() != nil {
			fmt.Fprintln(os.Stderr, "Mount failed. Confirm the official WinFsp runtime is installed.")
			status = 1
		}
	}()
	if len(os.Args) != 2 || len(os.Args[1]) != 2 || os.Args[1][0] < 'D' || os.Args[1][0] > 'Z' || os.Args[1][1] != ':' {
		fmt.Fprintln(os.Stderr, "Pass an unused drive letter (D: through Z:).")
		return 2
	}
	// cgofuse first probes by DLL name, then consults the WinFsp machine
	// install path. Exclude current directory and PATH from Windows probing.
	setSearch := syscall.NewLazyDLL("kernel32.dll").NewProc("SetDefaultDllDirectories")
	const loadLibrarySearchSystem32 = 0x800
	if result, _, _ := setSearch.Call(loadLibrarySearchSystem32); result == 0 {
		fmt.Fprintln(os.Stderr, "Could not restrict the WinFsp DLL search.")
		return 1
	}
	p := newPipe(os.Stdin, os.Stdout, 8*time.Second)
	defer p.close()
	// Do not mount if a parent has not supplied a live root over the inherited pipe.
	root, err := p.call(request{Action: "explorer-stat", Path: ""})
	if err != nil || !root.OK || !root.Directory {
		return 1
	}
	host := fuse.NewFileSystemHost(&filesystem{p: p, writable: root.CreateFiles})
	host.SetDirectIO(true)
	go func() {
		<-p.stop
		// Exiting the worker closes its WinFsp volume handle even if a callback is blocked.
		os.Exit(1)
	}()
	options := "volname=Nearline Phone,FileInfoTimeout=0,DirInfoTimeout=0"
	if !root.CreateFiles {
		options = "ro," + options
	}
	if !host.Mount(os.Args[1], []string{"-o", options}) {
		return 1
	}
	return 0
}

func main() { os.Exit(run()) }
