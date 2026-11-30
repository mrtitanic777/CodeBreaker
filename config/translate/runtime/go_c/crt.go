// Package crt is the runtime of the Go that CodeBreaker writes for C programs: the pieces of C's library a translated program calls, and the
// buffered standard output they share. A C string is a slice of bytes with a NUL last, as the program's own code treats it.
package crt

import (
	"bufio"
	"fmt"
	"math"
	"os"
	"strconv"
	"strings"
	"unsafe"
)

var out = bufio.NewWriterSize(os.Stdout, 1<<16)

// Flush writes what the program printed so far.
func Flush() { out.Flush() }

// Exit ends the program with a status, after flushing what it printed.
func Exit(code int) {
	out.Flush()
	os.Exit(code)
}

// B2I is the int a C comparison gives.
func B2I(b bool) int32 {
	if b {
		return 1
	}
	return 0
}

// CStr is a C string literal: the bytes of s and a NUL.
func CStr(s string) []int8 {
	p := make([]int8, len(s)+1)
	for i := 0; i < len(s); i++ {
		p[i] = int8(s[i])
	}
	return p
}

type char interface{ ~int8 | ~uint8 }

func goBytes[T char](p []T) []byte {
	var b []byte
	for _, c := range p {
		if c == 0 {
			break
		}
		b = append(b, byte(c))
	}
	return b
}

// Putchar writes one character.
func Putchar(c int32) int32 {
	out.WriteByte(byte(c))
	return int32(byte(c))
}

// Puts writes a string and a newline.
func Puts[T char](p []T) int32 {
	out.Write(goBytes(p))
	out.WriteByte('\n')
	return 1
}

// Strlen is the length of a string.
func Strlen[T char](p []T) uint64 {
	n := uint64(0)
	for _, c := range p {
		if c == 0 {
			break
		}
		n++
	}
	return n
}

// Strcmp compares two strings.
func Strcmp[T char](a, b []T) int32 {
	for i := 0; ; i++ {
		var x, y byte
		if i < len(a) {
			x = byte(a[i])
		}
		if i < len(b) {
			y = byte(b[i])
		}
		if x != y {
			if x < y {
				return -1
			}
			return 1
		}
		if x == 0 {
			return 0
		}
	}
}

// Strcpy copies a string and its NUL.
func Strcpy[T char](dst, src []T) []T {
	i := 0
	for ; i < len(src); i++ {
		dst[i] = src[i]
		if src[i] == 0 {
			break
		}
	}
	return dst
}

// Memset sets the first n bytes of what p points at.
func Memset[T any](p []T, c int32, n uint64) []T {
	var z T
	size := uint64(unsafe.Sizeof(z))
	count := int(n / size)
	switch {
	case c == 0:
		clear(p[:count])
	case size == 1:
		for i := 0; i < count; i++ {
			*(*byte)(unsafe.Pointer(&p[i])) = byte(c)
		}
	default:
		panic("memset of a nonzero byte over wider elements")
	}
	return p
}

// Memcpy copies n bytes between what two pointers point at.
func Memcpy[T any](dst, src []T, n uint64) []T {
	var z T
	count := int(n / uint64(unsafe.Sizeof(z)))
	copy(dst[:count], src[:count])
	return dst
}

type signed interface{ ~int8 | ~int16 | ~int32 | ~int64 }

// Abs is abs and labs.
func Abs[T signed](x T) T {
	if x < 0 {
		return -x
	}
	return x
}

// Atoi reads a number from the start of a string.
func Atoi[T char](p []T) int32 {
	s := strings.TrimLeft(string(goBytes(p)), " \t\n")
	end := 0
	for end < len(s) && (s[end] >= '0' && s[end] <= '9' || (end == 0 && (s[end] == '-' || s[end] == '+'))) {
		end++
	}
	v, _ := strconv.ParseInt(s[:end], 10, 64)
	return int32(v)
}

func asInt(v any) int64 {
	switch x := v.(type) {
	case int8:
		return int64(x)
	case int16:
		return int64(x)
	case int32:
		return int64(x)
	case int64:
		return x
	case uint8:
		return int64(x)
	case uint16:
		return int64(x)
	case uint32:
		return int64(int32(x))
	case uint64:
		return int64(x)
	}
	panic(fmt.Sprintf("printf: a number was expected, got %T", v))
}

func asUint(v any) uint64 {
	switch x := v.(type) {
	case int8:
		return uint64(uint8(x))
	case int16:
		return uint64(uint16(x))
	case int32:
		return uint64(uint32(x))
	case int64:
		return uint64(x)
	case uint8:
		return uint64(x)
	case uint16:
		return uint64(x)
	case uint32:
		return uint64(x)
	case uint64:
		return x
	}
	panic(fmt.Sprintf("printf: a number was expected, got %T", v))
}

func asFloat(v any) float64 {
	switch x := v.(type) {
	case float32:
		return float64(x)
	case float64:
		return x
	}
	panic(fmt.Sprintf("printf: a floating-point number was expected, got %T", v))
}

func asBytes(v any) []byte {
	switch x := v.(type) {
	case []int8:
		return goBytes(x)
	case []uint8:
		return goBytes(x)
	case nil:
		return []byte("(null)")
	}
	panic(fmt.Sprintf("printf: a string was expected, got %T", v))
}

// Printf formats as C's printf does: flags, width, precision, the length modifiers (which the arguments' own types make unnecessary) and the
// conversions d i u x X o c s f F e E g G and %%.
func Printf(format string, args ...any) int32 {
	var b []byte
	next := 0
	for i := 0; i < len(format); i++ {
		c := format[i]
		if c != '%' {
			b = append(b, c)
			continue
		}
		i++
		flags := ""
		for i < len(format) && strings.IndexByte("-+ #0", format[i]) >= 0 {
			flags += string(format[i])
			i++
		}
		width := ""
		for i < len(format) && format[i] >= '0' && format[i] <= '9' {
			width += string(format[i])
			i++
		}
		prec := ""
		if i < len(format) && format[i] == '.' {
			prec = "."
			i++
			for i < len(format) && format[i] >= '0' && format[i] <= '9' {
				prec += string(format[i])
				i++
			}
			if prec == "." {
				prec = ".0"
			}
		}
		for i < len(format) && strings.IndexByte("hlLzjtqI", format[i]) >= 0 {
			i++
		}
		if i >= len(format) {
			break
		}
		conv := format[i]
		if conv == '%' {
			b = append(b, '%')
			continue
		}
		arg := args[next]
		next++
		switch conv {
		case 'd', 'i':
			b = append(b, fmt.Sprintf("%"+flags+width+prec+"d", asInt(arg))...)
		case 'u':
			b = append(b, fmt.Sprintf("%"+flags+width+prec+"d", asUint(arg))...)
		case 'x', 'X', 'o':
			b = append(b, fmt.Sprintf("%"+flags+width+prec+string(conv), asUint(arg))...)
		case 'c':
			b = append(b, fmt.Sprintf("%"+strings.ReplaceAll(flags, "0", "")+width+"s", string([]byte{byte(asInt(arg))}))...)
		case 's':
			s := asBytes(arg)
			if prec != "" {
				n, _ := strconv.Atoi(prec[1:])
				if n < len(s) {
					s = s[:n]
				}
			}
			b = append(b, fmt.Sprintf("%"+strings.ReplaceAll(flags, "0", "")+width+"s", s)...)
		case 'f', 'F', 'e', 'E', 'g', 'G':
			f := asFloat(arg)
			verb := string(conv)
			if conv == 'F' {
				verb = "f"
			}
			if (conv == 'g' || conv == 'G') && prec == "" {
				prec = ".6"
			}
			switch {
			case math.IsInf(f, 0) || math.IsNaN(f):
				text := "nan"
				if math.IsInf(f, 1) {
					text = "inf"
				} else if math.IsInf(f, -1) {
					text = "-inf"
				}
				b = append(b, fmt.Sprintf("%"+strings.ReplaceAll(flags, "0", "")+width+"s", text)...)
			default:
				b = append(b, fmt.Sprintf("%"+flags+width+prec+verb, f)...)
			}
		default:
			panic("printf: the conversion %" + string(conv) + " is not written")
		}
	}
	out.Write(b)
	return int32(len(b))
}
