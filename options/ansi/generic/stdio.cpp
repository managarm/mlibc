#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>
#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <optional>

#include <abi-bits/fcntl.h>
#include <bits/ensure.h>
#include <frg/expected.hpp>
#include <frg/mutex.hpp>
#include <frg/printf.hpp>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/allocator.hpp>
#include <mlibc/charcode.hpp>
#include <mlibc/ctype.hpp>
#include <mlibc/debug.hpp>
#include <mlibc/file-io.hpp>
#include <mlibc/global-config.hpp>
#include <mlibc/locale.hpp>
#include <mlibc/lock.hpp>
#include <mlibc/stdlib.hpp>
#include <mlibc/strings.hpp>
#include <mlibc/wide.hpp>

template<typename Char, typename F>
struct PrintfAgent {
	PrintfAgent(F *formatter, frg::va_struct *vsp, int *format_error = nullptr)
	: _formatter{formatter}, _vsp{vsp}, _format_error{format_error} {
		auto l = mlibc::getActiveLocale();
		if constexpr (std::is_same_v<Char, char>) {
			locale_opts = frg::locale_options(
				l->numeric.get(DECIMAL_POINT).asString().data(),
				l->numeric.get(THOUSANDS_SEP).asString().data(),
				reinterpret_cast<const char *>(l->numeric.get(GROUPING).asByteSpan().data())
			);
		} else {
			wideDecimalPoint[0] = l->numeric.get(_NL_NUMERIC_DECIMAL_POINT_WC).asUint32();
			wideThousandSeparator[0] = l->numeric.get(_NL_NUMERIC_THOUSANDS_SEP_WC).asUint32();

			locale_opts = frg::locale_options<Char>(
				wideDecimalPoint,
				wideThousandSeparator,
				reinterpret_cast<const char *>(l->numeric.get(GROUPING).asByteSpan().data())
			);
		}
	}

	frg::expected<frg::format_error> operator() (Char c) {
		_formatter->append(c);
		return {};
	}

	frg::expected<frg::format_error> operator() (const Char *c, size_t n) {
		_formatter->append(c, n);
		return {};
	}

	frg::expected<frg::format_error> operator() (Char t, frg::format_options opts,
			frg::printf_size_mod szmod) {
		switch(t) {
		case 'C':
			// No length modifiers should be given to %C.
			__ensure(szmod == frg::printf_size_mod::default_size);
			szmod = frg::printf_size_mod::long_size;
			[[fallthrough]];
		case 'c':
			// %c only supports no size or `l`
			__ensure(szmod == frg::printf_size_mod::default_size || szmod == frg::printf_size_mod::long_size);
			if (szmod == frg::printf_size_mod::long_size) {
				auto c = static_cast<wchar_t>(frg::pop_arg<wint_t>(_vsp, &opts));

				if constexpr (std::is_same_v<Char, char>) {
					char c_buf[MB_LEN_MAX];
					mbstate_t shift_state = {};
					size_t res = wcrtomb(c_buf, c, &shift_state);
					if (res == size_t(-1)) {
						if(_format_error)
							*_format_error = errno;
						return frg::format_error::agent_error;
					}
					_formatter->append(c_buf, res);
				} else {
					_formatter->append(c);
				}
				break;
			}
			frg::do_printf_chars<Char, F>(*_formatter, t, opts, szmod, _vsp);
			break;
		case 'S':
			// No length modifiers should be given to %S.
			__ensure(szmod == frg::printf_size_mod::default_size);
			szmod = frg::printf_size_mod::long_size;
			[[fallthrough]];
		case 's':
			// %s only supports no size or `l`
			__ensure(szmod == frg::printf_size_mod::default_size || szmod == frg::printf_size_mod::long_size);
			frg::do_printf_chars<Char, F>(*_formatter, t, opts, szmod, _vsp);
			break;
		case 'p':
			// %p does not support any length modifiers.
			__ensure(szmod == frg::printf_size_mod::default_size);
			frg::do_printf_chars<Char, F>(*_formatter, t, opts, szmod, _vsp);
			break;
		case 'd': case 'i': case 'o': case 'x': case 'X': case 'b': case 'B': case 'u':
			__ensure(szmod != frg::printf_size_mod::longdouble_size);
			frg::do_printf_ints<Char, F>(*_formatter, t, opts, szmod, _vsp, locale_opts);
			break;
		case 'f': case 'F': case 'g': case 'G': case 'e': case 'E': case 'a': case 'A':
			__ensure(szmod != frg::printf_size_mod::char_size);
			__ensure(szmod != frg::printf_size_mod::short_size);
			__ensure(szmod != frg::printf_size_mod::longlong_size);
			__ensure(szmod != frg::printf_size_mod::intmax_size);
			__ensure(szmod != frg::printf_size_mod::native_size);
			frg::do_printf_floats<Char, F>(*_formatter, t, opts, szmod, _vsp, locale_opts);
			break;
		case 'm':
			__ensure(!opts.fill_zeros);
			__ensure(!opts.left_justify);
			__ensure(!opts.alt_conversion);
			__ensure(opts.minimum_width == 0);
			__ensure(szmod == frg::printf_size_mod::default_size);
			__ensure(!opts.precision);
			if constexpr (frg::SinkFor<F, char>)
				_formatter->append(strerror(errno));
			break;
		case 'n': {
			switch(szmod) {
			case frg::printf_size_mod::default_size: {
				auto p = frg::pop_arg<int *>(_vsp, &opts);
				*p = _formatter->count;
			} break;
			case frg::printf_size_mod::char_size: {
				auto p = frg::pop_arg<signed char *>(_vsp, &opts);
				*p = static_cast<signed char>(_formatter->count);
			} break;
			case frg::printf_size_mod::short_size: {
				auto p = frg::pop_arg<short *>(_vsp, &opts);
				*p = static_cast<short>(_formatter->count);
			} break;
			case frg::printf_size_mod::long_size: {
				auto p = frg::pop_arg<long *>(_vsp, &opts);
				*p = static_cast<long>(_formatter->count);
			} break;
			case frg::printf_size_mod::longlong_size: {
				auto p = frg::pop_arg<long long *>(_vsp, &opts);
				*p = static_cast<long long>(_formatter->count);
			} break;
			case frg::printf_size_mod::longdouble_size:
				__ensure(!"Illegal size for %n printf modifier");
				break;
			case frg::printf_size_mod::native_size: {
				auto p = frg::pop_arg<ptrdiff_t *>(_vsp, &opts);
				*p = static_cast<ptrdiff_t>(_formatter->count);
			} break;
			case frg::printf_size_mod::intmax_size: {
				auto p = frg::pop_arg<intmax_t *>(_vsp, &opts);
				*p = static_cast<intmax_t>(_formatter->count);
			} break;
			}

			break;
		}
		default:
			mlibc::infoLogger() << "\e[31mmlibc: Unknown printf terminator '"
					<< t << "'\e[39m" << frg::endlog;
			__ensure(!"Illegal printf terminator");
		}

		return {};
	}

	std::optional<frg::printf_arg_type> format_type(Char t, frg::printf_size_mod sz) {
		switch(t) {
			case 'C':
				return frg::printf_arg_type::WCHAR;
			case 'c':
				if (sz == frg::printf_size_mod::long_size)
					return frg::printf_arg_type::WCHAR;
				else
					return frg::printf_arg_type::CHAR;
			case 'S': case 's': case 'n':
				return frg::printf_arg_type::POINTER;
			case 'f': case 'F': case 'g': case 'G': case 'e': case 'E': case 'a': case 'A':
				return frg::printf_arg_type::DOUBLE;
			case 'd': case 'i': case 'b': case 'B': case 'o': case 'x': case 'X': case 'u':
				return frg::printf_arg_type::INT;
			default:
				if constexpr (std::is_same_v<Char, char>) {
					_formatter->append("unknown format '");
					_formatter->append(t);
					_formatter->append('\'');
				} else {
					_formatter->append(L"unknown format '");
					_formatter->append(t);
					_formatter->append(L'\'');
				}
				return std::nullopt;
		}
	}

private:
	F *_formatter;
	frg::locale_options<Char> locale_opts;
	frg::va_struct *_vsp;
	int *_format_error;

	wchar_t wideDecimalPoint[2] = { L'\0', L'\0' };
	wchar_t wideThousandSeparator[2] = { L'\0', L'\0' };
};

namespace {

size_t fwrite_unlocked_ignore_orientation(const void *buffer, size_t size, size_t count, mlibc::abstract_file *file) {
	if(!size || !count)
		return 0;

	// Distinguish two cases here: If the object size is one, we perform byte-wise writes.
	// Otherwise, we try to write each object individually.
	if(size == 1) {
		size_t progress = 0;
		while(progress < count) {
			size_t chunk;
			if(int e = file->write((const char *)buffer + progress,
					count - progress, &chunk)) {
				errno = e;
				file->__status_bits |= __MLIBC_ERROR_BIT;
				break;
			}else if(!chunk) {
				// TODO: Handle eof.
				break;
			}

			progress += chunk;
		}

		return progress;
	}else{
		for(size_t i = 0; i < count; i++) {
			size_t progress = 0;
			while(progress < size) {
				size_t chunk;
				if(int e = file->write((const char *)buffer + i * size + progress,
						size - progress, &chunk)) {
					errno = e;
					file->__status_bits |= __MLIBC_ERROR_BIT;
					break;
				}else if(!chunk) {
					// TODO: Handle eof.
					break;
				}

				progress += chunk;
			}

			if(progress < size)
				return i;
		}

		return count;
	}
}

wint_t fputwc_unlocked(wchar_t c, mlibc::abstract_file *f) {
	if (!f->check_orientation(mlibc::stream_orientation::wide)) {
		f->__status_bits |= __MLIBC_ERROR_BIT;
		errno = EIO;
		return WEOF;
	}

	if (mlibc::iswascii(c)) {
		char d = c;
		if(fwrite_unlocked_ignore_orientation(&d, 1, 1, f) != 1)
			c = WEOF;
	} else {
		char mbbuf[MB_LEN_MAX];
		int mbbuf_len = wcrtomb(mbbuf, c, &f->_mbstate);

		if (mbbuf_len < 0) {
			c = WEOF;
			f->__status_bits |= __MLIBC_ERROR_BIT;
		} else {
			int written = fwrite_unlocked_ignore_orientation(mbbuf, 1, mbbuf_len, f);
			if (written != mbbuf_len) {
				c = WEOF;
				f->__status_bits |= __MLIBC_ERROR_BIT;
			}
		}
	}

	return c;
}

wint_t fgetwc_unlocked(mlibc::abstract_file *f) {
	if (!f->check_orientation(mlibc::stream_orientation::wide)) {
		f->__status_bits |= __MLIBC_ERROR_BIT;
		errno = EIO;
		return WEOF;
	}

	// POSIX: If the EOF indicator is set, return WEOF.
	if (f->__status_bits & __MLIBC_EOF_BIT)
		return WEOF;

	mbstate_t state = __MLIBC_MBSTATE_INITIALIZER;
	size_t conversion_res = 0;
	wchar_t wc = L'\0';

	do {
		size_t read = 0;
		char c = '\0';
		int err = f->read(&c, 1, &read);
		if (err) {
			f->__status_bits |= __MLIBC_ERROR_BIT;
			errno = err;
			return WEOF;
		} else if (!read) {
			f->__status_bits |= __MLIBC_EOF_BIT;
			return WEOF;
		}

		conversion_res = mlibc::mbrtowc(&wc, &c, 1, &state, mlibc::utf8_charcode());
		if (conversion_res == size_t(-1)) {
			f->__status_bits |= __MLIBC_ERROR_BIT;
			errno = EILSEQ;
			return WEOF;
		}
	} while (conversion_res == size_t(-2));

	return wc;
}

wint_t ungetwc_unlocked(wint_t c, mlibc::abstract_file *f) {
	if (!f->check_orientation(mlibc::stream_orientation::wide)) {
		f->__status_bits |= __MLIBC_ERROR_BIT;
		errno = EIO;
		return WEOF;
	}

	if (c == WEOF)
		return WEOF;

	char buf[MB_LEN_MAX];
	mbstate_t state = __MLIBC_MBSTATE_INITIALIZER;
	auto encoding = mlibc::wcrtomb(buf, static_cast<wchar_t>(c), &state, mlibc::utf8_charcode());
	if (encoding == size_t(-1))
		return WEOF;

	for (size_t i = 0; i < encoding; i++) {
		int ret = f->unget(buf[encoding - 1 - i]);
		if (ret == EOF)
			return WEOF;
	}

	// POSIX: A successful call to ungetwc shall clear the EOF indicator for the stream.
	if (encoding)
		f->__status_bits &= ~__MLIBC_EOF_BIT;

	return c;
}

int fputws_unlocked(const wchar_t *__restrict ws, mlibc::abstract_file *f) {
	if (!f->check_orientation(mlibc::stream_orientation::wide)) {
		f->__status_bits |= __MLIBC_ERROR_BIT;
		errno = EIO;
		return -1;
	}

	char buf[512];

	while (ws) {
		auto len = wcsrtombs(buf, (const wchar_t **__restrict)&ws, sizeof(buf), &f->_mbstate);
		if (len == size_t(-1))
			return -1;

		auto written = fwrite_unlocked_ignore_orientation(buf, 1, len, f);
		if (written != len)
			return 1;

		if (len == 0)
			break;
	}

	return 1;
}

template <typename From, typename To = std::conditional_t<std::is_same_v<From, char>, wchar_t, char>>
size_t convertString(To *dest, const From **__restrict src, size_t src_max, size_t dest_max, mbstate_t *__restrict ps) {
	if constexpr (std::is_same_v<From, char>) {
		return mbsnrtowcs(dest, src, src_max, dest_max, ps);
	} else {
		return wcsnrtombs(dest, src, src_max, dest_max, ps);
	}
}

} // namespace

template <typename Char>
struct StreamPrinter {
	using char_type = Char;

	StreamPrinter(mlibc::abstract_file *stream)
	: stream(stream), count(0), failed(false) { }

	void append(Char c) {
		if (failed)
			return;

		if constexpr (std::is_same_v<Char, char>) {
			if (fwrite_unlocked(&c, 1, 1, stream) != 1) {
				failed = true;
				return;
			}
		} else if (fputwc_unlocked(c, stream) == WEOF) {
			failed = true;
			return;
		}

		count++;
	}

	void append(const Char *str) {
		append(str, frg::generic_strlen(str));
	}

	void append(const char *str)
	requires (std::is_same_v<Char, wchar_t>) {
		append(str, strlen(str));
	}

	void append(const wchar_t *ws)
	requires (std::is_same_v<Char, char>) {
		append(ws, wcslen(ws));
	}

	void append(const Char *str, size_t n) {
		if (failed)
			return;

		if constexpr (std::is_same_v<Char, char>) {
			if (n && fwrite_unlocked(str, n, 1, stream) != 1) {
				failed = true;
				return;
			}
			count += n;
		} else {
			for (size_t i = 0; i < n && str[i]; i++) {
				append(str[i]);
				if (failed)
					return;
			}
		}
	}

	template <typename C>
	void append(const C *str, size_t n)
	requires (!std::is_same_v<Char, C>) {
		Char buf[512];
		mbstate_t state = { };

		const C *curr = str;

		while (n > 0 && curr) {
			const C *start = curr;

			size_t num_chars = convertString(buf, &curr, n, sizeof(buf) / sizeof(*buf), &state);
			if (num_chars == size_t(-1)) {
				failed = true;
				return;
			}

			append(buf, num_chars);
			if (failed)
				return;

			if (!curr) {
				break;
			} else {
				size_t consumed = curr - start;

				if (consumed > n || !consumed)
					break;

				n -= consumed;
			}
		}
	}

	template <typename C>
	void append(const C *str, size_t n, size_t m)
	requires (!std::is_same_v<Char, C>) {
		Char buf[512];
		mbstate_t state = { };

		const C *curr = str;

		while (n > 0 && curr) {
			const C *start = curr;

			size_t num_chars = convertString(buf, &curr, SIZE_MAX, frg::min(n, m), &state);
			if (num_chars == size_t(-1)) {
				failed = true;
				return;
			}

			append(buf, num_chars);
			if (failed)
				return;

			if (!curr) {
				break;
			} else {
				size_t consumed = curr - start;

				if (consumed > n || !consumed)
					break;

				n -= consumed;
			}
		}
	}

	template <typename C>
	void append(const C *str, size_t n, size_t m)
	requires (std::is_same_v<Char, C>) {
		return append(str, frg::min(n, m));
	}

	mlibc::abstract_file *stream;
	size_t count;
	bool failed;
};

static_assert(frg::SinkFor<StreamPrinter<char>>);
static_assert(frg::SinkFor<StreamPrinter<char>, wchar_t>);
static_assert(frg::SinkFor<StreamPrinter<wchar_t>>);
static_assert(frg::SinkFor<StreamPrinter<wchar_t>, wchar_t>);

template <typename Char>
struct BufferPrinter {
	using char_type = Char;

	BufferPrinter(Char *buffer)
	: buffer(buffer), count(0) { }

	void append(Char c) {
		buffer[count] = c;
		count++;
	}

	void append(char c)
	requires (std::is_same_v<Char, wchar_t>) {
		auto ret = btowc(c);
		if (ret != WEOF)
			buffer[count++] = ret;
	}

	void append(wchar_t wc)
	requires (std::is_same_v<Char, char>) {
		mbstate_t state = {};
		auto ret = wcrtomb(buffer + count, wc, &state);
		if (ret != static_cast<size_t>(-1))
			count += ret;
	}

	template <typename C>
	void append(const C *s) {
		auto str_len = frg::generic_strlen(s);
		append(s, str_len, SIZE_MAX);
	}

	template <typename C>
	void append(const C *str, size_t n) {
		append(str, n, SIZE_MAX);
	}

	void append(const char *str, size_t src_max, size_t dest_max)
	requires (std::is_same_v<Char, char>) {
		auto str_len = frg::min(mlibc::strnlen(str, src_max), dest_max);
		memcpy(buffer + count, str, str_len);
		count += str_len;
	}

	void append(const wchar_t *str, size_t src_max, size_t dest_max)
	requires (std::is_same_v<Char, wchar_t>) {
		auto str_len = frg::min(mlibc::wcsnlen(str, src_max), dest_max);
		wcsncpy(buffer + count, str, str_len);
		count += str_len;
	}

	template <typename C>
	void append(const C *str, size_t src_max, size_t dest_max)
	requires (!std::is_same_v<C, Char>) {
		const C *src = str;
		mbstate_t state = {};
		size_t written = convertString(buffer + count, &src, src_max, dest_max, &state);
		if (written != static_cast<size_t>(-1))
			count += written;
	}

	Char *buffer;
	size_t count;
};

static_assert(frg::SinkFor<BufferPrinter<char>>);
static_assert(frg::SinkFor<BufferPrinter<char>, wchar_t>);
static_assert(frg::SinkFor<BufferPrinter<wchar_t>>);
static_assert(frg::SinkFor<BufferPrinter<wchar_t>, wchar_t>);

template <typename Char>
struct LimitedPrinter {
	using char_type = Char;

	LimitedPrinter(Char *buffer, size_t limit)
	: buffer(buffer), limit(limit), count(0) { }

	void append(Char c) {
		if(count < limit)
			buffer[count] = c;
		count++;
	}

	void append(char c)
	requires (std::is_same_v<Char, wchar_t>) {
		if (count < limit) {
			auto ret = btowc(c);
			if (ret != WEOF)
				buffer[count++] = ret;
		} else {
			count++;
		}
	}

	void append(wchar_t wc)
	requires (std::is_same_v<Char, char>) {
		mbstate_t state = {};
		if (count < limit) {
			auto ret = wcrtomb(buffer + count, wc, &state);
			if (ret != static_cast<size_t>(-1))
				count += ret;
		} else {
			char mb[MB_CUR_MAX];
			auto ret = wcrtomb(mb, wc, &state);
			if (ret != static_cast<size_t>(-1))
				count += ret;
		}
	}

	template <typename C>
	void append(const C *s) {
		auto str_len = frg::generic_strlen(s);
		append(s, str_len, SIZE_MAX);
	}

	template <typename C>
	void append(const C *str, size_t n) {
		append(str, n, SIZE_MAX);
	}

	void append(const char *str, size_t src_max, size_t dest_max)
	requires (std::is_same_v<Char, char>) {
		auto str_len = mlibc::strnlen(str, src_max);
		auto copy_len = frg::min(str_len, frg::min(dest_max, remaining()));
		strncpy(buffer + count, str, copy_len);
		count += str_len;
	}

	void append(const char *str, size_t src_max, size_t dest_max)
	requires (std::is_same_v<Char, wchar_t>) {
		const char *src = str;
		mbstate_t state = {};
		size_t total = mbsnrtowcs(nullptr, &src, src_max, 0, &state);

		if (count < limit) {
			src = str;
			state = {};
			mbsnrtowcs(buffer + count, &src, src_max, frg::min(dest_max, remaining()), &state);
		}

		count += frg::min(total, dest_max);
	}

	void append(const wchar_t *str, size_t src_max, size_t dest_max)
	requires (std::is_same_v<Char, char>) {
		const wchar_t *src = str;
		mbstate_t state = {};
		size_t total = wcsnrtombs(nullptr, &src, src_max, 0, &state);

		if (count < limit) {
			src = str;
			state = {};
			wcsnrtombs(buffer + count, &src, src_max, frg::min(dest_max, remaining()), &state);
		}

		count += frg::min(total, dest_max);
	}

	void append(const wchar_t *str, size_t src_max, size_t dest_max)
	requires (std::is_same_v<Char, wchar_t>) {
		auto str_len = mlibc::wcsnlen(str, src_max);
		auto copy_len = frg::min(str_len, frg::min(dest_max, remaining()));
		wcsncpy(buffer + count, str, copy_len);
		count += str_len;
	}

	size_t remaining() const {
		if (count < limit)
			return limit - count;
		return 0;
	}

	// The number of valid bytes in the buffer is min(limit, count).
	Char *buffer;
	// Maximum number of charcters to output.
	size_t limit;
	// Tracks the number of characters that would be output.
	size_t count;
};

static_assert(frg::SinkFor<LimitedPrinter<char>>);
static_assert(frg::SinkFor<LimitedPrinter<char>, wchar_t>);
static_assert(frg::SinkFor<LimitedPrinter<wchar_t>>);
static_assert(frg::SinkFor<LimitedPrinter<wchar_t>, wchar_t>);

struct ResizePrinter {
	using char_type = char;

	ResizePrinter()
	: buffer(nullptr), limit(0), count(0) { }

	void expand() {
		if(count == limit) {
			auto new_limit = frg::max(2 * limit, size_t(16));
			auto new_buffer = reinterpret_cast<char *>(malloc(new_limit));
			__ensure(new_buffer);
			memcpy(new_buffer, buffer, count);
			free(buffer);
			buffer = new_buffer;
			limit = new_limit;
		}
		__ensure(count < limit);
	}

	void append(char c) {
		expand();
		buffer[count] = c;
		count++;
	}

	void append(const char *str) {
		for(size_t i = 0; str[i]; i++)
			append(str[i]);
	}

	void append(const char *str, size_t n) {
		for(size_t i = 0; i < n; i++)
			append(str[i]);
	}

	void append(const char *str, size_t n, size_t m) {
		return append(str, frg::min(n, m));
	}

	void append(const wchar_t *str, size_t n) {
		char buf[512];
		mbstate_t state = { };

		const wchar_t *curr = str;
		size_t remaining = n;

		while (remaining > 0 && curr) {
			const wchar_t *start = curr;

			size_t num_chars = wcsnrtombs(buf, &curr, remaining, sizeof(buf), &state);
			if (num_chars == size_t(-1))
				return;

			append(buf, num_chars);

			if (!curr) {
				break;
			} else {
				size_t consumed = curr - start;

				if (consumed > remaining || !consumed)
					break;

				remaining -= consumed;
			}
		}
	}

	char *buffer;
	size_t limit;
	size_t count;
};

static_assert(frg::SinkFor<ResizePrinter>);

int remove(const char *filename) {
	if(int e = mlibc::sysdep_or_enosys<Rmdir>(filename); e) {
		if (e == ENOTDIR) {
			if(e = mlibc::sysdep_or_enosys<Unlinkat>(AT_FDCWD, filename, 0); e) {
				errno = e;
				return -1;
			}

			return 0;
		}
		errno = e;
		return -1;
	}

	return 0;
}

int rename(const char *path, const char *new_path) {
	if(int e = mlibc::sysdep_or_enosys<Rename>(path, new_path); e) {
		errno = e;
		return -1;
	}
	return 0;
}

FILE *tmpfile(void) {
	MLIBC_CHECK_OR_ENOSYS(mlibc::IsImplemented<Unlinkat>, nullptr);

	int fd = 0;
	char pattern[] = "/tmp/tmpfile_XXXXXX";
	int res = mlibc::mkostemps(pattern, 0, 0, &fd);
	if (res)
		return nullptr;

	res = mlibc::sysdep_or_panic<Unlinkat>(AT_FDCWD, pattern, 0);
	if (res) {
		mlibc::sysdep<Close>(fd);
		errno = res;
		return nullptr;
	}

	return frg::construct<mlibc::fd_file>(getAllocator(), fd, mlibc::file_dispose_cb<mlibc::fd_file>);

}

char *tmpnam(char *buf) {
	static thread_local char internalBuffer[L_tmpnam];
	char *result = buf ? buf : internalBuffer;

	for (size_t i = 0; i < 100; i++) {
		int ret = snprintf(result, L_tmpnam, "/tmp/tmpnam_%06X", rand() & 0xFFFFFF);
		if (ret < 18)
			return nullptr;

		int fd;
		ret = mlibc::sysdep<Open>(result, O_RDONLY, 0666, &fd);
		if (ret == 0) {
			mlibc::sysdep<Close>(fd);
		} else {
			return result;
		}
	}

	return nullptr;
}

// fflush() is provided by the POSIX sublibrary
// fopen() is provided by the POSIX sublibrary
FILE *freopen(const char *__restrict path, const char *__restrict mode, FILE *__restrict f) {
	auto file = static_cast<mlibc::abstract_file *>(f);
	frg::unique_lock lock(file->_lock);

	if(int e = file->reopen(path, mode); e) {
		errno = e;
		return nullptr;
	}

    return f;
}

void setbuf(FILE *__restrict stream, char *__restrict buffer) {
	setvbuf(stream, buffer, buffer ? _IOFBF : _IONBF, BUFSIZ);
}
// setvbuf() is provided by the POSIX sublibrary

void setlinebuf(FILE *stream) {
	setvbuf(stream, nullptr, _IOLBF, 0);
}

void setbuffer(FILE *f, char *buf, size_t size) {
	setvbuf(f, buf, buf ? _IOFBF : _IONBF, size);
}

// byte-oriented (POSIX)
int fprintf(FILE *__restrict stream, const char *__restrict format, ...) {
	// orientation checking in vfprintf
	va_list args;
	va_start(args, format);
	int result = vfprintf(stream, format, args);
	va_end(args);
	return result;
}

// byte-oriented (POSIX)
int fscanf(FILE *__restrict stream, const char *__restrict format, ...) {
	// orientation checking in vfscanf
	va_list args;
	va_start(args, format);
	int result = vfscanf(stream, format, args);
	va_end(args);
	return result;
}

// byte-oriented (POSIX)
int printf(const char *__restrict format, ...) {
	// orientation checking in vfprintf
	va_list args;
	va_start(args, format);
	int result = vfprintf(stdout, format, args);
	va_end(args);
	return result;
}

namespace {

enum {
	SCANF_TYPE_CHAR,
	SCANF_TYPE_SHORT,
	SCANF_TYPE_INTMAX,
	SCANF_TYPE_L,
	SCANF_TYPE_LL,
	SCANF_TYPE_PTRDIFF,
	SCANF_TYPE_SIZE_T,
	SCANF_TYPE_INT
};

void store_int(void *dest, unsigned int size, unsigned long long i) {
	switch (size) {
		case SCANF_TYPE_CHAR:
			*(char *)dest = i;
			break;
		case SCANF_TYPE_SHORT:
			*(short *)dest = i;
			break;
		case SCANF_TYPE_INTMAX:
			*(intmax_t *)dest = i;
			break;
		case SCANF_TYPE_L:
			*(long *)dest = i;
			break;
		case SCANF_TYPE_LL:
			*(long long *)dest = i;
			break;
		case SCANF_TYPE_PTRDIFF:
			*(ptrdiff_t *)dest = i;
			break;
		case SCANF_TYPE_SIZE_T:
			*(size_t *)dest = i;
			break;
		/* fallthrough */
		case SCANF_TYPE_INT:
		default:
			*(int *)dest = i;
			break;
	}
}

void store_float(void *dest, unsigned int size, long double f) {
	switch (size) {
		case SCANF_TYPE_LL:
			*(long double *)dest = f;
			break;
		case SCANF_TYPE_L:
			*(double *)dest = f;
			break;
		default:
			*(float *)dest = f;
			break;
	}
}

template<typename H, typename Char>
int do_scanf(H &handler, const Char *fmt, __builtin_va_list args, mlibc::localeinfo *l = mlibc::getActiveLocale()) {
	#define NOMATCH_CHECK(cond) ({ if(cond) return match_count; }) // if cond is true, matching error
	#define EOF_CHECK(cond) ({ if(cond) return match_count ? match_count : EOF; }) // if cond is true, no more data to read
	int match_count = 0;
	for (; *fmt; fmt++) {
		if (isspace(*fmt)) {
			while (isspace(fmt[1])) fmt++;
			while (isspace(handler.look_ahead()))
					handler.consume();
			continue;
		}

		if (*fmt != '%' || fmt[1] == '%') {
			if (*fmt == '%')
				fmt++;
			char c = handler.look_ahead();
			EOF_CHECK(c == '\0');
			NOMATCH_CHECK(c != *fmt);
			handler.consume();
			continue;
		}

		void *dest = nullptr;
		/* %n$ format */
		if (isdigit(*fmt) && fmt[1] == '$') {
			/* TODO: dest = get_arg_at_pos(args, *fmt -'0'); */
			fmt += 3;
		} else {
			if (fmt[1] != '*') {
				dest = va_arg(args, void*);
			}
			fmt++;
		}

		bool allocate_buf = false;
		auto temp_dest = frg::string<MemoryAllocator>{getAllocator()};
		auto temp_wdest = frg::basic_string<wchar_t, MemoryAllocator>{getAllocator()};
		int count = 0;

		const auto append_to_buffer = [&](wchar_t c) {
			size_t res = 0;
			char c_buf[MB_LEN_MAX];

			if (c == L'\0') {
				res = 1;
				c_buf[0] = '\0';
			} else {
				mbstate_t shift_state = {};
				res = wcrtomb(c_buf, c, &shift_state);
				__ensure(res != size_t(-1));
			}

			if (allocate_buf) {
				for (size_t i = 0; i < res; i++)
					temp_dest += c_buf[i];
			} else {
				char *typed_dest = (char *)dest;
				if(typed_dest)
					memcpy(typed_dest + count, c_buf, res);
			}

			count += res;
		};

		const auto append_to_wbuffer = [&](wchar_t c) {
			if(allocate_buf) {
				temp_wdest += c;
			} else {
				wchar_t *typed_dest = (wchar_t *)dest;
				if(typed_dest)
					typed_dest[count] = c;
			}

			count++;
		};

		int width = 0;
		if (*fmt == '*') {
			fmt++;
		} else if (*fmt == '\'') {
			/* TODO: numeric seperators locale stuff */
			mlibc::infoLogger() << "do_scanf: \' not implemented!" << frg::endlog;
			fmt++;
			continue;
		} else if (*fmt == 'm') {
			allocate_buf = true;
			fmt++;
		} else if (*fmt >= '0' && *fmt <= '9') {
			/* read in width specifier */
			width = 0;
			while (*fmt >= '0' && *fmt <= '9') {
				width = width * 10 + (*fmt - '0');
				fmt++;
				continue;
			}
		}

		/* type modifiers */
		unsigned int type = SCANF_TYPE_INT;
		unsigned int base = 10;
		switch (*fmt) {
			case 'h': {
				if (fmt[1] == 'h') {
					type = SCANF_TYPE_CHAR;
					fmt += 2;
					break;
				}
				type = SCANF_TYPE_SHORT;
				fmt++;
				break;
			}
			case 'j': {
				type = SCANF_TYPE_INTMAX;
				fmt++;
				break;
			}
			case 'l': {
				if (fmt[1] == 'l') {
					type = SCANF_TYPE_LL;
					fmt += 2;
					break;
				}
				type = SCANF_TYPE_L;
				fmt++;
				break;
			}
			case 'L': {
				type = SCANF_TYPE_LL;
				fmt++;
				break;
			}
			case 'q': {
				type = SCANF_TYPE_LL;
				fmt++;
				break;
			}
			case 't': {
				type = SCANF_TYPE_PTRDIFF;
				fmt++;
				break;
			}
			 case 'z': {
				type = SCANF_TYPE_SIZE_T;
				fmt++;
				break;
			}
		}

		// Leading whitespace is skipped for most conversions except these.
		if (*fmt != 'c' && *fmt != '[' && *fmt != 'n') {
			while (isspace(handler.look_ahead()))
				handler.consume();
		}

		switch (*fmt) {
			case 'd':
			case 'u':
				base = 10;
				[[fallthrough]];
			case 'i': {
				bool is_negative = false;
				unsigned long long res = 0;
				int consumed = 0;
				char c = handler.look_ahead();
				EOF_CHECK(c == '\0');

				if(c == '-') {
					handler.consume();
					consumed++;
					is_negative = true;
				} else if(c == '+') {
					handler.consume();
					consumed++;
				}

				if(*fmt == 'i' && (!width || consumed < width) && handler.look_ahead() == '0') {
					handler.consume();
					consumed++;
					c = handler.look_ahead();
					if(tolower(c) == 'x' && (!width || consumed < width)) {
						handler.consume();
						consumed++;
						base = 16;
					} else if(tolower(c) == 'b' && (!width || consumed < width)) {
						handler.consume();
						consumed++;
						base = 2;
					} else {
						base = 8;
					}
				}

				c = handler.look_ahead();
				int count = 0;
				switch (base) {
					case 10:
						NOMATCH_CHECK(!isdigit(c) || (width && consumed >= width));
						while ((!width || consumed < width) && c >= '0' && c <= '9') {
							handler.consume();
							consumed++;
							res = res * 10 + (c - '0');
							c = handler.look_ahead();
						}
						break;
					case 16:
						while (!width || consumed < width) {
							if (c >= '0' && c <= '9') {
								handler.consume();
								res = res * 16 + (c - '0');
							} else if (c >= 'a' && c <= 'f') {
								handler.consume();
								res = res * 16 + (c - 'a' + 10);
							} else if (c >= 'A' && c <= 'F') {
								handler.consume();
								res = res * 16 + (c - 'A' + 10);
							} else {
								break;
							}
							count++;
							consumed++;
							c = handler.look_ahead();
						}
						NOMATCH_CHECK(count == 0);
						break;
					case 8:
						while ((!width || consumed < width) && c >= '0' && c <= '7') {
							handler.consume();
							consumed++;
							res = res * 8 + (c - '0');
							c = handler.look_ahead();
						}
						// no need for a match check, the starting 0 was already consumed
						break;
					case 2:
						while ((!width || consumed < width) && (c == '0' || c == '1')) {
							handler.consume();
							consumed++;
							res = res * 2 + (c - '0');
							count++;
							c = handler.look_ahead();
						}
						NOMATCH_CHECK(count == 0);
						break;
				}

				if (dest) {
					if(is_negative)
						store_int(dest, type, -res);
					else
						store_int(dest, type, res);
				}
				break;
			}
			case 'o': {
				bool is_negative = false;
				unsigned long long res = 0;
				int consumed = 0;
				char c = handler.look_ahead();
				EOF_CHECK(c == '\0');

				if(c == '-') {
					handler.consume();
					consumed++;
					is_negative = true;
				} else if(c == '+') {
					handler.consume();
					consumed++;
				}

				c = handler.look_ahead();
				NOMATCH_CHECK(!(c >= '0' && c <= '7') || (width && consumed >= width));
				while ((!width || consumed < width) && c >= '0' && c <= '7') {
					handler.consume();
					consumed++;
					res = res * 8 + (c - '0');
					c = handler.look_ahead();
				}

				if (dest) {
					if(is_negative)
						store_int(dest, type, -res);
					else
						store_int(dest, type, res);
				}
				break;
			}
			case 'x':
			case 'X': {
				bool is_negative = false;
				unsigned long long res = 0;
				char c = handler.look_ahead();
				int digit_count = 0;
				int consumed = 0;
				EOF_CHECK(c == '\0');

				if(c == '-') {
					handler.consume();
					consumed++;
					is_negative = true;
				} else if(c == '+') {
					handler.consume();
					consumed++;
				}

				c = handler.look_ahead();
				if (c == '0' && (!width || consumed < width)) {
					handler.consume();
					consumed++;
					c = handler.look_ahead();
					if (tolower(c) == 'x' && (!width || consumed < width)) {
						handler.consume();
						consumed++;
						c = handler.look_ahead();
					} else {
						digit_count++;
					}
				}

				while (!width || consumed < width) {
					if (c >= '0' && c <= '9') {
						handler.consume();
						res = res * 16 + (c - '0');
					} else if (c >= 'a' && c <= 'f') {
						handler.consume();
						res = res * 16 + (c - 'a' + 10);
					} else if (c >= 'A' && c <= 'F') {
						handler.consume();
						res = res * 16 + (c - 'A' + 10);
					} else {
						break;
					}
					digit_count++;
					consumed++;
					c = handler.look_ahead();
				}
				NOMATCH_CHECK(digit_count == 0);

				if (dest) {
					if(is_negative)
						store_int(dest, type, -res);
					else
						store_int(dest, type, res);
				}
				break;
			}
			case 'b': {
				bool is_negative = false;
				unsigned long long res = 0;
				char c = handler.look_ahead();
				int count = 0;
				EOF_CHECK(c == '\0');

				if(c == '-') {
					handler.consume();
					c = handler.look_ahead();
					is_negative = true;
				} else if(c == '+') {
					handler.consume();
					c = handler.look_ahead();
				}

				if (c == '0') {
					handler.consume();
					count = 1;
					c = handler.look_ahead();
					if (tolower(c) == 'b') {
						count = 0;
						handler.consume();
						c = handler.look_ahead();
					}
				}
				while (true) {
					if (c == '0' || c == '1') {
						handler.consume();
						res = res * 2 + (c - '0');
					} else {
						break;
					}
					count++;
					c = handler.look_ahead();
				}
				NOMATCH_CHECK(count == 0);

				if (dest) {
					if(is_negative)
						store_int(dest, type, -res);
					else
						store_int(dest, type, res);
				}
				break;
			}
			case 's': {
				Char c = handler.look_ahead();
				EOF_CHECK(c == '\0');
				while (c && !isspace(c)) {
					handler.consume();

					if(type == SCANF_TYPE_L)
						append_to_wbuffer(c);
					else
						append_to_buffer(c);

					c = handler.look_ahead();
					if (width && count >= width)
						break;
				}
				NOMATCH_CHECK(count == 0);

				if(type == SCANF_TYPE_L)
					append_to_wbuffer(L'\0');
				else
					append_to_buffer('\0');

				break;
			}
			case 'c': {
				Char c = handler.look_ahead();
				EOF_CHECK(c == '\0');
				if (!width)
					width = 1;
				while (c && count < width) {
					handler.consume();

					if(type == SCANF_TYPE_L)
						append_to_wbuffer(c);
					else
						append_to_buffer(c);

					c = handler.look_ahead();
				}
				break;
			}
			case '[': {
				fmt++;
				bool invert = *fmt == '^';
				if (invert)
					fmt++;

				auto decodeChar = [](frg::basic_string_view<Char> view, size_t off) {
					if constexpr (std::is_same_v<Char, char>) {
						mbstate_t mbs{};
						wchar_t wc;
						auto len = mbrtowc(&wc, &view[off], view.size() - off, &mbs);
						__ensure(len > 0);
						return std::make_pair(wc, len);
					} else {
						return std::make_pair(view[off], 1);
					}
				};

				size_t scan_offset = *fmt == ']' ? 1 : 0;
				frg::basic_string_view remaining{fmt};
				size_t len = remaining.find_first(']', scan_offset);
				EOF_CHECK(len == size_t(-1));
				auto scansetView = remaining.sub_string(0, len);

				auto inScanset = [&](wchar_t c) -> bool {
					size_t off = 0;

					while (off < scansetView.size()) {
						auto [first_char, first_char_len] = decodeChar(scansetView, off);

						if (first_char == c)
							return !invert;

						if (off + first_char_len + 1 == scansetView.size() && scansetView[off + first_char_len] == '-') {
							return (c == '-') ? !invert : invert;
						} else if ((off + first_char_len + 1) < scansetView.size() && scansetView[off + first_char_len] == L'-' && c > first_char) {
							// determine end of range
							auto [second_char, second_char_len] = decodeChar(scansetView, off + first_char_len + 1);

							if (c <= second_char)
								return !invert;
							off += first_char_len + 1 + second_char_len;
							continue;
						}
						off++;
					}

					return invert;
				};

				fmt += scansetView.size();

				auto nextChar = [&]() -> wchar_t {
					if constexpr (std::is_same_v<Char, char>) {
						wchar_t wc;
						char part = handler.look_ahead();
						mbstate_t state{};

						int res = mbrtowc(&wc, &part, 1, &state);

						while (res < 0) {
							handler.consume();
							part = handler.look_ahead();
							res = mbrtowc(&wc, &part, 1, &state);
						}

						return wc;
					} else {
						return handler.look_ahead();
					}
				};

				wchar_t c = nextChar();
				EOF_CHECK(c == '\0');
				while (c && (!width || count < width)) {
					if (!inScanset(c))
						break;
					handler.consume();

					if(type == SCANF_TYPE_L)
						append_to_wbuffer(c);
					else
						append_to_buffer(c);

					c = nextChar();
				}
				NOMATCH_CHECK(count == 0);

				if(type == SCANF_TYPE_L)
					append_to_wbuffer(L'\0');
				else
					append_to_buffer('\0');

				break;
			}
			case 'p': {
				unsigned long long res = 0;
				char c = handler.look_ahead();
				int count = 0;
				EOF_CHECK(c == '\0');

				if (c == '0') {
					handler.consume();
					count = 1;
					c = handler.look_ahead();
					if (tolower(c) == 'x') {
						count = 0;
						handler.consume();
						c = handler.look_ahead();
					}
				}

				while (true) {
					if (c >= '0' && c <= '9') {
						handler.consume();
						res = res * 16 + (c - '0');
					} else if (c >= 'a' && c <= 'f') {
						handler.consume();
						res = res * 16 + (c - 'a' + 10);
					} else if (c >= 'A' && c <= 'F') {
						handler.consume();
						res = res * 16 + (c - 'A' + 10);
					} else {
						break;
					}
					count++;
					c = handler.look_ahead();
				}
				NOMATCH_CHECK(count == 0);
				void **typed_dest = (void **)dest;
				if (typed_dest)
					*typed_dest = (void *)(uintptr_t)res;
				break;
			}
			case 'n': {
				if(dest) {
					switch(type) {
					case SCANF_TYPE_CHAR:
						*(signed char *)dest = (signed char)handler.num_consumed;
						break;
					case SCANF_TYPE_SHORT:
						*(short *)dest = (short)handler.num_consumed;
						break;
					case SCANF_TYPE_INTMAX:
						*(intmax_t *)dest = (intmax_t)handler.num_consumed;
						break;
					case SCANF_TYPE_L:
						*(long *)dest = (long)handler.num_consumed;
						break;
					case SCANF_TYPE_LL:
						*(long long *)dest = (long long)handler.num_consumed;
						break;
					case SCANF_TYPE_PTRDIFF:
						*(ptrdiff_t *)dest = (ptrdiff_t)handler.num_consumed;
						break;
					case SCANF_TYPE_SIZE_T:
						*(size_t *)dest = (size_t)handler.num_consumed;
						break;
					case SCANF_TYPE_INT:
						*(int *)dest = (int)handler.num_consumed;
						break;
					}
				}

				continue;
			}
			case 'a':
			case 'A':
			case 'e':
			case 'E':
			case 'f':
			case 'F':
			case 'g':
			case 'G': {
				bool is_negative = false;
				long double divisor = 10;
				long double result = 0;
				int base = 10;
				int count = 0;
				bool dot = false; // set to true once a decimal point has been hit
				Char c = handler.look_ahead();
				EOF_CHECK(c == '\0');

				if (c == '-' || c == '+') {
					handler.consume();
					is_negative = c == '-';
					c = handler.look_ahead();
				}

				// nan?
				if (tolower(c) == 'n') {
					handler.consume();
					c = handler.look_ahead();
					if (tolower(c) != 'a')
						return match_count;

					handler.consume();
					c = handler.look_ahead();
					if (tolower(c) != 'n')
						return match_count;

					handler.consume();
					if (dest)
						store_float(dest, type, NAN);

					break;
				}

				// inf?
				if (tolower(c) == 'i') {
					handler.consume();
					c = handler.look_ahead();
					size_t i = 0;
					for (; i < strlen("nfinity"); i++) {
						if (tolower(c) != "nfinity"[i])
							break;
						handler.consume();
						c = handler.look_ahead();
					}

					NOMATCH_CHECK(i != 2 && i != 7);

					if (dest)
						store_float(dest, type, is_negative ? -INFINITY : INFINITY);

					break;
				}

				if (c == '0') {
					handler.consume();
					count = 1;
					c = handler.look_ahead();

					if (c == 'x' || c == 'X') {
						divisor = 16;
						base = 16;
						count = 0;
						handler.consume();
						c = handler.look_ahead();
					}
				}

				wchar_t wideDecimalPoint[2] = { L'\0', L'\0' };
				auto decimal = [&]() -> frg::basic_string_view<Char> {
					if constexpr (std::is_same_v<Char, char>) {
						auto s = l->numeric.get(DECIMAL_POINT).asString();
						auto len = frg::generic_strnlen<char>(s.data(), s.size());
						if (len)
							return s.sub_string(0, len);
						return frg::string_view{"."};
					} else {
						wideDecimalPoint[0] = l->numeric.get(_NL_NUMERIC_DECIMAL_POINT_WC).asUint32();
						if (!wideDecimalPoint[0])
							wideDecimalPoint[0] = L'.';
						return {wideDecimalPoint, 1};
					}
				}();

				while ((base == 16 ? isxdigit(c) : isdigit(c)) || (!dot && c == decimal[0])) {
					if (!dot && c == decimal[0]) {
						handler.consume();
						if (decimal.size() > 1) {
							bool match = true;
							for (size_t i = 1; i < decimal.size(); i++) {
								c = handler.look_ahead();
								if (c != decimal[i]) {
									match = false;
									break;
								}
								handler.consume();
							}
							if (!match)
								return match_count;
						}
						dot = true;
						c = handler.look_ahead();
						continue;
					}

					handler.consume();

					long double character_value;
					if (base == 10 || (c >= '0' && c <= '9'))
						character_value = c - '0';
					else if (base == 16 && tolower(c) >= 'a' && tolower(c) <= 'f')
						character_value = tolower(c) - 'a' + 10;
					else
						break;

					if (dot) {
						result = result + character_value / divisor;
						divisor *= base;
					} else {
						result = result * base + character_value;
					}

					++count;
					c = handler.look_ahead();
				}

				NOMATCH_CHECK(count == 0);

				if (c == 'e' || c == 'E') {
					handler.consume();
					c = handler.look_ahead();

					bool exp_negative = false;

					if (c == '-' || c == '+') {
						handler.consume();
						exp_negative = c == '-';
						c = handler.look_ahead();
					}

					int exp = 0;

					while (isdigit(c)) {
						handler.consume();
						exp = exp * 10 + (c - '0');
						c = handler.look_ahead();
					}

					if (exp_negative)
						exp = -exp;

					result *= pow(10.0, exp);
				} else if (c == 'p' || c == 'P') {
					handler.consume();
					c = handler.look_ahead();

					bool exp_negative = false;

					if (c == '-' || c == '+') {
						handler.consume();
						exp_negative = c == '-';
						c = handler.look_ahead();
					}

					int exp = 0;

					while (isdigit(c)) {
						handler.consume();
						exp = exp * 10 + (c - '0');
						c = handler.look_ahead();
					}

					if (exp_negative)
						exp = -exp;

					result *= pow(2.0, exp);
				}

				if (dest)
					store_float(dest, type, is_negative ? -result : result);
				break;
			}
		}

		if(allocate_buf && dest) {
			if(type == SCANF_TYPE_L) {
				wchar_t *temp = (wchar_t *)getAllocator().allocate((temp_wdest.size() + 1) * sizeof(wchar_t));
				memcpy(temp, temp_wdest.data(), temp_wdest.size() * sizeof(wchar_t));
				temp[temp_wdest.size()] = L'\0';

				wchar_t **dest_ptr = (wchar_t **)dest;
				*dest_ptr = temp;
			} else {
				char *temp = (char *)getAllocator().allocate(temp_dest.size() + 1);
				memcpy(temp, temp_dest.data(), temp_dest.size());
				temp[temp_dest.size()] = '\0';

				char **dest_ptr = (char **)dest;
				*dest_ptr = temp;
			}
		}

		if (dest) match_count++;
	}
	return match_count;
}

} // namespace

// byte-oriented (POSIX)
int scanf(const char *__restrict format, ...) {
	// orientation checking in vfscanf
	va_list args;
	va_start(args, format);
	int result = vfscanf(stdin, format, args);
	va_end(args);
	return result;
}

int snprintf(char *__restrict buffer, size_t max_size, const char *__restrict format, ...) {
	va_list args;
	va_start(args, format);
	int result = vsnprintf(buffer, max_size, format, args);
	va_end(args);
	return result;
}

int sprintf(char *__restrict buffer, const char *__restrict format, ...) {
	va_list args;
	va_start(args, format);
	int result = vsprintf(buffer, format, args);
	va_end(args);
	return result;
}

int sscanf(const char *__restrict buffer, const char *__restrict format, ...) {
	va_list args;
	va_start(args, format);

	int result = vsscanf(buffer, format, args);

	va_end(args);
	return result;
}

// byte-oriented (POSIX)
int vfprintf(FILE *__restrict stream, const char *__restrict format, __builtin_va_list args) {
	auto f = static_cast<mlibc::abstract_file *>(stream);
	if (!f->check_orientation(mlibc::stream_orientation::byte)) {
		f->__status_bits |= __MLIBC_ERROR_BIT;
		errno = EIO;
		return -1;
	}

	frg::va_struct vs;
	frg::arg arg_list[NL_ARGMAX + 1];
	vs.arg_list = arg_list;
	va_copy(vs.args, args);
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);
	StreamPrinter<char> p{file};
	int format_error = 0;
	if (mlibc::globalConfig().debugPrintf)
		mlibc::infoLogger() << "vfprintf(\"" << format << "\")" << frg::endlog;
	auto res = frg::printf_format<char, NL_ARGMAX>(
			PrintfAgent<char, decltype(p)>{&p, &vs, &format_error}, format, &vs);
	if (!res) {
		errno = format_error ? format_error : EINVAL;
		return -1;
	}
	if (p.failed)
		return -1;

	return p.count;
}

int vfscanf(FILE *__restrict stream, const char *__restrict format, __builtin_va_list args) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);

	if (!file->check_orientation(mlibc::stream_orientation::byte)) {
		file->__status_bits |= __MLIBC_ERROR_BIT;
		errno = EIO;
		return -1;
	}

	struct {
		char look_ahead() {
			char c;
			size_t actual_size;
			file->read(&c, 1, &actual_size);
			if (actual_size)
				file->unget(c);
			return actual_size ? c : 0;
		}

		char consume() {
			char c;
			size_t actual_size;
			file->read(&c, 1, &actual_size);
			if (actual_size)
				num_consumed++;
			return actual_size ? c : 0;
		}

		mlibc::abstract_file *file;
		int num_consumed;
	} handler = {file, 0};

	return do_scanf(handler, format, args);
}

// byte-oriented (POSIX)
int vprintf(const char *__restrict format, __builtin_va_list args){
	// orientation checking in vfprintf
	return vfprintf(stdout, format, args);
}

int vscanf(const char *__restrict format, __builtin_va_list args) {
	// orientation checking in vfscanf
	return vfscanf(stdin, format, args);
}

int vsnprintf(char *__restrict buffer, size_t max_size,
		const char *__restrict format, __builtin_va_list args) {
	frg::va_struct vs;
	frg::arg arg_list[NL_ARGMAX + 1];
	vs.arg_list = arg_list;
	va_copy(vs.args, args);
	LimitedPrinter p{buffer, max_size ? max_size - 1 : 0};
	if (mlibc::globalConfig().debugPrintf)
		mlibc::infoLogger() << "vsnprintf(\"" << format << "\")" << frg::endlog;

	auto res = frg::printf_format<char, NL_ARGMAX>(PrintfAgent<char, decltype(p)>{&p, &vs}, format, &vs);
	if (!res) {
		errno = EINVAL;
		return -1;
	}
	if (max_size)
		p.buffer[frg::min(max_size - 1, p.count)] = 0;
	return p.count;
}

int vsprintf(char *__restrict buffer, const char *__restrict format, __builtin_va_list args) {
	frg::va_struct vs;
	frg::arg arg_list[NL_ARGMAX + 1];
	vs.arg_list = arg_list;
	va_copy(vs.args, args);
	BufferPrinter p(buffer);

	if (mlibc::globalConfig().debugPrintf)
		mlibc::infoLogger() << "vsprintf(\"" << format << "\")" << frg::endlog;
	auto res = frg::printf_format<char, NL_ARGMAX>(PrintfAgent<char, decltype(p)>{&p, &vs}, format, &vs);
	if (!res) {
		errno = EINVAL;
		return -1;
	}
	p.buffer[p.count] = 0;
	return p.count;
}

int vsscanf(const char *__restrict buffer, const char *__restrict format, __builtin_va_list args) {
	struct {
		char look_ahead() {
			return *buffer;
		}

		char consume() {
			num_consumed++;
			return *buffer++;
		}

		const char *buffer;
		int num_consumed;
	} handler = {buffer, 0};

	int result = do_scanf(handler, format, args);

	return result;
}

// wide-oriented (POSIX)
int fwprintf(FILE *__restrict stream, const wchar_t *__restrict format, ...) {
	va_list args;
	va_start(args, format);
	int result = vfwprintf(stream, format, args);
	va_end(args);
	return result;
}

// wide-oriented (POSIX)
int fwscanf(FILE *__restrict stream, const wchar_t *__restrict format, ...) {
	va_list args;
	va_start(args, format);
	int result = vfwscanf(stream, format, args);
	va_end(args);
	return result;
}

// wide-oriented (POSIX)
int vfwprintf(FILE *__restrict stream, const wchar_t *__restrict format, __builtin_va_list args) {
	frg::va_struct vs;
	frg::arg arg_list[NL_ARGMAX + 1];
	vs.arg_list = arg_list;
	va_copy(vs.args, args);
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);
	StreamPrinter<wchar_t> p{file};
//	mlibc::infoLogger() << "printf(" << format << ")" << frg::endlog;
	auto res = frg::printf_format<wchar_t, NL_ARGMAX>(PrintfAgent<wchar_t, decltype(p)>{&p, &vs}, format, &vs);
	if (!res) {
		errno = EINVAL;
		return -1;
	}
	if (p.failed)
		return -1;

	return p.count;
}

// wide-oriented (POSIX)
int vfwscanf(FILE *__restrict stream, const wchar_t *__restrict format, __builtin_va_list args) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);

	struct {
		wchar_t look_ahead() {
			if (peek)
				return *peek;

			auto c = fgetwc_unlocked(file);
			if (c != WEOF) {
				peek = c;
				return c;
			}
			return 0;
		}

		wchar_t consume() {
			if (peek) {
				auto c = *peek;
				peek = frg::null_opt;
				num_consumed++;
				return c;
			}
			auto c = fgetwc_unlocked(file);
			num_consumed++;
			return (c != WEOF) ? c : 0;
		}

		mlibc::abstract_file *file;
		size_t num_consumed = 0;
		frg::optional<wchar_t> peek = frg::null_opt;
	} handler = {file};

	return do_scanf(handler, format, args);
}

int swprintf(wchar_t *__restrict buffer, size_t n, const wchar_t *__restrict format, ...) {
	va_list args;
	va_start(args, format);
	int result = vswprintf(buffer, n, format, args);
	va_end(args);
	return result;
}

int swscanf(const wchar_t *__restrict buffer, const wchar_t *__restrict format, ...) {
	va_list args;
	va_start(args, format);
	int result = vswscanf(buffer, format, args);
	va_end(args);
	return result;
}

int vswprintf(wchar_t *__restrict buffer, size_t n, const wchar_t *__restrict format, __builtin_va_list args) {
	frg::va_struct vs;
	frg::arg arg_list[NL_ARGMAX + 1];
	vs.arg_list = arg_list;
	va_copy(vs.args, args);
	LimitedPrinter<wchar_t> p{buffer, n ? n - 1 : 0};
//	mlibc::infoLogger() << "printf(" << format << ")" << frg::endlog;
	auto res = frg::printf_format<wchar_t, NL_ARGMAX>(PrintfAgent<wchar_t, decltype(p)>{&p, &vs}, format, &vs);
	if (!res) {
		errno = EINVAL;
		return -1;
	} else if (p.count >= n) {
		errno = EOVERFLOW;
		return -1;
	}
	if (n)
		p.buffer[frg::min(n - 1, p.count)] = 0;
	return p.count;
}

int vswscanf(const wchar_t *__restrict buffer, const wchar_t *__restrict format, __builtin_va_list args) {
	struct {
		wchar_t look_ahead() {
			return *buffer;
		}

		wchar_t consume() {
			num_consumed++;
			return *buffer++;
		}

		const wchar_t *buffer;
		int num_consumed;
	} handler = {buffer, 0};

	int result = do_scanf(handler, format, args);

	return result;
}

// wide-oriented (POSIX)
int wprintf(const wchar_t *__restrict format, ...) {
	va_list args;
	va_start(args, format);
	int result = vfwprintf(stdout, format, args);
	va_end(args);
	return result;
}

// wide-oriented (POSIX)
int wscanf(const wchar_t *__restrict format, ...) {
	va_list args;
	va_start(args, format);
	int result = vfwscanf(stdin, format, args);
	va_end(args);
	return result;
}

int vwprintf(const wchar_t *__restrict format, __builtin_va_list args) {
	return vfwprintf(stdout, format, args);
}

int vwscanf(const wchar_t *__restrict format, __builtin_va_list args) {
	return vfwscanf(stdin, format, args);
}

// byte-oriented (POSIX)
int fgetc(FILE *stream) {
	auto f = static_cast<mlibc::abstract_file *>(stream);
	if (!f->check_orientation(mlibc::stream_orientation::byte)) {
		f->__status_bits |= __MLIBC_ERROR_BIT;
		errno = EIO;
		return EOF;
	}

	unsigned char c;
	auto bytes_read = fread(&c, 1, 1, stream);
	if(bytes_read != 1)
		return EOF;
	return static_cast<int>(c);
}

// byte-oriented (POSIX)
char *fgets(char *__restrict buffer, int max_size, FILE *__restrict stream) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);
	return fgets_unlocked(buffer, max_size, stream);
}

int fputc_unlocked(int c, FILE *stream) {
	char d = c;
	if(fwrite_unlocked(&d, 1, 1, stream) != 1)
		return EOF;
	return static_cast<unsigned char>(c);
}

// byte-oriented (POSIX)
int fputc(int c, FILE *stream) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);
	return fputc_unlocked(c, stream);
}

// byte-oriented
int fputs_unlocked(const char *__restrict string, FILE *__restrict stream) {
	// fwrite with a length of 0 will return 0, so we need to explicitly allow
	// zero length strings.
	size_t length = strlen(string);
	if (length != 0 && fwrite_unlocked(string, length, 1, stream) != 1)
		return EOF;
	return 1;
}

// byte-oriented (POSIX)
int fputs(const char *__restrict string, FILE *__restrict stream) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);
	return fputs_unlocked(string, stream);
}

// byte-oriented
int getc_unlocked(FILE *stream) {
	return fgetc_unlocked(stream);
}

// byte-oriented (POSIX)
int getc(FILE *stream) {
	return fgetc(stream);
}

// byte-oriented
int getchar_unlocked(void) {
	return fgetc_unlocked(stdin);
}

// byte-oriented (POSIX)
int getchar(void) {
	return fgetc(stdin);
}

char *gets(char *s){
	return fgets(s, INT_MAX, stdin);
}

// byte-oriented
int putc_unlocked(int c, FILE *stream) {
	char d = c;
	if(fwrite_unlocked(&d, 1, 1, stream) != 1)
		return EOF;
	return c;
}

// byte-oriented (POSIX)
int putc(int c, FILE *stream) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);
	return putc_unlocked(c, stream);
}

int putchar_unlocked(int c) {
	return putc_unlocked(c, stdout);
}

// byte-oriented (POSIX)
int putchar(int c) {
	auto file = static_cast<mlibc::abstract_file *>(stdout);
	frg::unique_lock lock(file->_lock);
	return putchar_unlocked(c);
}

// byte-oriented (POSIX)
int puts(const char *string) {
	auto file = static_cast<mlibc::abstract_file *>(stdout);
	frg::unique_lock lock(file->_lock);

	size_t len = strlen(string);
	if(fwrite_unlocked_ignore_orientation(string, 1, len, file) != len)
		return EOF;
	if(fwrite_unlocked_ignore_orientation("\n", 1, 1, file) != 1)
		return EOF;

	return 1;
}

// wide-oriented (POSIX)
wint_t fgetwc(FILE *stream) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);
	return fgetwc_unlocked(file);
}

// wide-oriented (POSIX)
wchar_t *fgetws(wchar_t *__restrict ws, int n, FILE *__restrict stream) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);

	if (!n)
		return ws;

	for(int i = 0; i < (n - 1); i++) {
		wint_t c = fgetwc_unlocked(file);
		if (c == WEOF)
			break;
		*ws++ = c;
		if (c == L'\n')
			break;
	}

	*ws = 0;

	if (file->__status_bits & __MLIBC_ERROR_BIT)
		return nullptr;

	return ws;
}

// wide-oriented (POSIX)
wint_t fputwc(wchar_t c, FILE *stream) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);
	return fputwc_unlocked(c, file);
}

// wide-oriented (POSIX)
int fputws(const wchar_t *__restrict ws, FILE *__restrict file_base) {
	auto file = static_cast<mlibc::abstract_file *>(file_base);
	frg::unique_lock lock(file->_lock);
	return fputws_unlocked(ws, file);
}

int fwide(FILE *stream, int mode) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);

	if (mode > 0 && file->_orientation == mlibc::stream_orientation::none)
		file->_orientation = mlibc::stream_orientation::wide;
	else if (mode < 0 && file->_orientation == mlibc::stream_orientation::none)
		file->_orientation = mlibc::stream_orientation::byte;

	return std::to_underlying(file->_orientation);
}

// wide-oriented (POSIX)
wint_t getwc(FILE *stream) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);
	return fgetwc_unlocked(file);
}

// wide-oriented (POSIX)
wint_t getwchar(void) {
	auto file = static_cast<mlibc::abstract_file *>(stdin);
	frg::unique_lock lock(file->_lock);
	return fgetwc_unlocked(file);
}

// wide-oriented (POSIX)
wint_t putwc(wchar_t c, FILE *f) {
	auto file = static_cast<mlibc::abstract_file *>(f);
	frg::unique_lock lock(file->_lock);
	return fputwc_unlocked(c, file);
}

// wide-oriented (POSIX)
wint_t putwchar(wchar_t c) {
	auto file = static_cast<mlibc::abstract_file *>(stdout);
	frg::unique_lock lock(file->_lock);
	return fputwc_unlocked(c, file);
}

// wide-oriented (POSIX)
wint_t ungetwc(wint_t c, FILE *stream) {
	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);

	return ungetwc_unlocked(c, file);
}

// byte-oriented (POSIX)
size_t fread(void *buffer, size_t size, size_t count, FILE *file_base) {
	auto file = static_cast<mlibc::abstract_file *>(file_base);
	frg::unique_lock lock(file->_lock);

	if (!file->check_orientation(mlibc::stream_orientation::byte)) {
		file->__status_bits |= __MLIBC_ERROR_BIT;
		errno = EIO;
		return EOF;
	}

	return fread_unlocked(buffer, size, count, file_base);
}

// byte-oriented (POSIX)
size_t fwrite(const void *buffer, size_t size , size_t count, FILE *file_base) {
	auto file = static_cast<mlibc::abstract_file *>(file_base);
	frg::unique_lock lock(file->_lock);

	if (!file->check_orientation(mlibc::stream_orientation::byte)) {
		file->__status_bits |= __MLIBC_ERROR_BIT;
		errno = EIO;
		return EOF;
	}

	return fwrite_unlocked(buffer, size, count, file_base);
}

int fgetpos(FILE *__restrict f, fpos_t *__restrict out) {
	auto file = static_cast<mlibc::abstract_file *>(f);
	off_t current_offset;

	if(int e = file->tell(&current_offset); e) {
		errno = e;
		return -1;
	}

	*out = static_cast<fpos_t>(current_offset);

	return 0;
}

// fseek() is provided by the POSIX sublibrary
int fsetpos(FILE *f, const fpos_t *pos) {
	auto file = static_cast<mlibc::abstract_file *>(f);
	frg::unique_lock lock(file->_lock);
	if(int e = file->seek(*pos, SEEK_SET); e) {
		errno = e;
		return -1;
	}
	return 0;
}
// ftell() is provided by the POSIX sublibrary

void clearerr(FILE *file_base) {
	file_base->__status_bits = 0;
}

int feof(FILE *file_base) {
	return file_base->__status_bits & __MLIBC_EOF_BIT;
}

int ferror(FILE *file_base) {
	return file_base->__status_bits & __MLIBC_ERROR_BIT;
}

void perror(const char *string) {
	int error = errno;
	if (string && *string) {
		fprintf(stderr, "%s: ", string);
	}
	fprintf(stderr, "%s\n", strerror(error));
}

// POSIX extensions.

// byte-oriented (POSIX)
ssize_t getline(char **line, size_t *n, FILE *stream) {
	return getdelim(line, n, '\n', stream);
}

// byte-oriented (POSIX)
ssize_t getdelim(char **line, size_t *n, int delim, FILE *stream) {
	// Otherwise, we cannot store the buffer / size.
	if(!line || !n) {
		errno = EINVAL;
		return -1;
	}

	char *buffer = *line;
	/* set the starting capacity to 512 if buffer = NULL */
	size_t capacity = (!buffer) ? 512 : *n;
	size_t nwritten = 0;

	auto file = static_cast<mlibc::abstract_file *>(stream);
	frg::unique_lock lock(file->_lock);

	// Avoid allocating if we've already hit the end
	auto c = fgetc_unlocked(stream);
	if (c == EOF || ferror(stream)) {
		return -1;
	} else {
		file->unget(c);
	}

	while (true) {
		// Fill the buffer
		while (buffer && capacity > 0 && nwritten < capacity - 1) {
			auto c = fgetc_unlocked(stream);
			if (ferror(stream)) {
				return -1;
			} else if (c == EOF) {
				buffer[nwritten] = 0;
				return nwritten;
			}

			buffer[nwritten++] = c;

			if (c == delim) {
				buffer[nwritten] = 0;
				return nwritten;
			}
		}

		// Double the size of the buffer (but make sure it's at least 1024)
		capacity = (capacity >= 1024) ? capacity * 2 : 1024;
		buffer = reinterpret_cast<char *>(getAllocator().reallocate(*line, capacity));
		if (!buffer) {
			errno = ENOMEM;
			return -1;
		}

		*line = buffer;
		*n = capacity;
	}
}

// GLIBC extensions.

int asprintf(char **out, const char *format, ...) {
	va_list args;
	va_start(args, format);
	int result = vasprintf(out, format, args);
	va_end(args);
	return result;
}

int vasprintf(char **out, const char *format, __builtin_va_list args) {
	frg::va_struct vs;
	frg::arg arg_list[NL_ARGMAX + 1];
	vs.arg_list = arg_list;
	va_copy(vs.args, args);
	ResizePrinter p;
	if (mlibc::globalConfig().debugPrintf)
		mlibc::infoLogger() << "vasprintf(\"" << format << "\")" << frg::endlog;
	auto res = frg::printf_format<char, NL_ARGMAX>(PrintfAgent<char, decltype(p)>{&p, &vs}, format, &vs);
	if (!res) {
		errno = EINVAL;
		return -1;
	}
	p.expand();
	p.buffer[p.count] = 0;
	*out = p.buffer;
	return p.count;
}

// Linux unlocked I/O extensions.

// These always take the lock, even under FSETLOCKING_BYCALLER: that mode only
// disables the locking that stdio functions perform internally.
void flockfile(FILE *file_base) {
	static_cast<mlibc::abstract_file *>(file_base)->_lock.futexlock.lock();
}

void funlockfile(FILE *file_base) {
	static_cast<mlibc::abstract_file *>(file_base)->_lock.futexlock.unlock();
}

int ftrylockfile(FILE *file_base) {
	return static_cast<mlibc::abstract_file *>(file_base)->_lock.futexlock.try_lock() ? 0 : 1;
}

void clearerr_unlocked(FILE *file_base) {
	file_base->__status_bits = 0;
}

int feof_unlocked(FILE *file_base) {
	return file_base->__status_bits & __MLIBC_EOF_BIT;
}

int ferror_unlocked(FILE *file_base) {
	return file_base->__status_bits & __MLIBC_ERROR_BIT;
}

// byte-oriented
int fgetc_unlocked(FILE *stream) {
	unsigned char d;
	if(fread_unlocked(&d, 1, 1, stream) != 1)
		return EOF;
	return (int)d;
}

// byte-oriented
size_t fread_unlocked(void *buffer, size_t size, size_t count, FILE *file_base) {
	auto file = static_cast<mlibc::abstract_file *>(file_base);
	if(!size || !count)
		return 0;

	// Distinguish two cases here: If the object size is one, we perform byte-wise reads.
	// Otherwise, we try to read each object individually.
	if(size == 1) {
		size_t progress = 0;
		while(progress < count) {
			size_t chunk;
			if(int e = file->read((char *)buffer + progress,
					count - progress, &chunk)) {
				errno = e;
				return 0;
			}else if(!chunk) {
				// TODO: Handle eof.
				break;
			}

			progress += chunk;
		}

		return progress;
	}else{
		for(size_t i = 0; i < count; i++) {
			size_t progress = 0;
			while(progress < size) {
				size_t chunk;
				if(int e = file->read((char *)buffer + i * size + progress,
						size - progress, &chunk)) {
					errno = e;
					return 0;
				}else if(!chunk) {
					// TODO: Handle eof.
					break;
				}

				progress += chunk;
			}

			if(progress < size)
				return i;
		}

		return count;
	}
}

// byte-oriented
size_t fwrite_unlocked(const void *buffer, size_t size, size_t count, FILE *file_base) {
	auto file = static_cast<mlibc::abstract_file *>(file_base);

	if (file->_orientation == mlibc::stream_orientation::wide)
		return EOF;
	else if (file->_orientation == mlibc::stream_orientation::none)
		file->_orientation = mlibc::stream_orientation::byte;

	return fwrite_unlocked_ignore_orientation(buffer, size, count, file);
}

// byte-oriented
char *fgets_unlocked(char *__restrict buffer, int max_size, FILE *__restrict stream) {
	__ensure(max_size > 0);
	for(int i = 0; ; i++) {
		if(i == max_size - 1) {
			buffer[i] = 0;
			return buffer;
		}

		auto c = fgetc_unlocked(stream);

		// If fgetc() fails, there is either an EOF or an I/O error.
		if(c == EOF) {
			if(i) {
				buffer[i] = 0;
				return buffer;
			} else {
				// In this case, the buffer is not changed.
				return nullptr;
			}
		} else {
			buffer[i] = c;
		}

		if(c == '\n') {
			buffer[i + 1] = 0;
			return buffer;
		}
	}
}
