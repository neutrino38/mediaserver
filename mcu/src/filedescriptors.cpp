#include "filedescriptors.h"

#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <sys/resource.h>

#include <algorithm>
#include <atomic>

#include "log.h"

namespace
{
//Cinq sessions RTP au plus (RTP + RTCP), les réveils des deux réacteurs et une
//marge pour les fichiers et les flux sortants.
const unsigned long PerCall = 16;

std::atomic<unsigned long> reserved{64};
}

unsigned long FileDescriptors::Limit()
{
	rlimit files;
	if (getrlimit(RLIMIT_NOFILE, &files) != 0)
		return 1024;
	return files.rlim_cur;
}

unsigned long FileDescriptors::RaiseLimit()
{
	rlimit files;
	if (getrlimit(RLIMIT_NOFILE, &files) != 0)
		return Limit();
	if (files.rlim_cur != files.rlim_max)
	{
		files.rlim_cur = files.rlim_max;
		if (setrlimit(RLIMIT_NOFILE, &files) != 0)
			Error("-FileDescriptors: cannot raise the limit of open files (%s)\n", strerror(errno));
	}
	return Limit();
}

unsigned long FileDescriptors::InUse()
{
	DIR* dir = opendir("/proc/self/fd");
	if (!dir)
		return 0;
	unsigned long count = 0;
	while (dirent* entry = readdir(dir))
		if (entry->d_name[0] != '.')
			++count;
	closedir(dir);
	//Sans celui de opendir
	return count - 1;
}

void FileDescriptors::SetReserve(unsigned long descriptors)
{
	reserved = descriptors;
}

unsigned long FileDescriptors::FitReserve(unsigned long reserve, unsigned long limit)
{
	return std::min(reserve, limit / 2);
}

bool FileDescriptors::HasRoomForCall()
{
	const unsigned long limit = Limit();
	const unsigned long inUse = InUse();

	if (inUse + PerCall + FitReserve(reserved, limit) <= limit)
		return true;

	Error("-FileDescriptors: %lu of %lu open files in use, no room for a new call\n", inUse, limit);
	return false;
}
