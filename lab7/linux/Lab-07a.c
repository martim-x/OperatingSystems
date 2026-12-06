#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <time.h>

static long long civil_seconds(const struct tm *value)
{
    long long year = (long long)value->tm_year + 1899;
    long long days = 365 * year + year / 4 - year / 100 + year / 400 + value->tm_yday;
    return days * 86400 + value->tm_hour * 3600 + value->tm_min * 60 + value->tm_sec;
}

int main(void)
{
    time_t now = time(NULL);
    struct tm utc, local;
    if (now == (time_t)-1 || !gmtime_r(&now, &utc) || !localtime_r(&now, &local)) {
        return 1;
    }

    long long offset = (civil_seconds(&local) - civil_seconds(&utc)) / 60;
    int magnitude = (int)(offset < 0 ? -offset : offset);
    if (printf(u8"%04d\u2013%02d\u2013%02d\u2013T\u2013%02d:%02d:%02d%c%02d:%02d\n",
        local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
        local.tm_hour, local.tm_min, local.tm_sec,
        offset < 0 ? '-' : '+', magnitude / 60, magnitude % 60) < 0) {
        return 1;
    }
    return fflush(stdout) == EOF;
}
