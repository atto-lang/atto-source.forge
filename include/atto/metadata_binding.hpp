#pragma once
// Trusted POSIX launcher primitive. No environment lookup or ambient fd3 claim.
// Call before opening runtime resources; retain this owner until sink quiescence.
#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>
namespace atto::forge {
class MetadataBinding final {
    int owned_=-1;
    explicit MetadataBinding(int owned) noexcept:owned_(owned){}
    static void check(int fd) {
        const int flags=::fcntl(fd,F_GETFL);
        if(flags<0)throw std::system_error(errno,std::generic_category(),"metadata access mode");
#ifdef O_PATH
        if((flags&O_PATH)!=0)throw std::invalid_argument("metadata descriptor is path-only");
#endif
        const int mode=flags&O_ACCMODE;
        if(mode!=O_WRONLY&&mode!=O_RDWR)throw std::invalid_argument("metadata descriptor is not writable");
        struct stat info{};
        if(::fstat(fd,&info)<0)throw std::system_error(errno,std::generic_category(),"metadata descriptor stat");
        if(!(S_ISREG(info.st_mode)||S_ISFIFO(info.st_mode)||S_ISSOCK(info.st_mode)||S_ISCHR(info.st_mode)))
            throw std::invalid_argument("unsupported metadata descriptor kind");
        // Conservative alias defense: same inode/device is not a distinct sink.
        // Use explicit stderr mode for a shared physical queue, not a duplicate.
        for(int peer=0;peer<3;++peer){
            struct stat other{};
            if(::fstat(peer,&other)<0){if(errno==EBADF)continue;throw std::system_error(errno,std::generic_category(),"stdio peer stat");}
            if(info.st_dev==other.st_dev&&info.st_ino==other.st_ino)
                throw std::invalid_argument("metadata aliases a standard stream");
        }
    }
public:
    // No config (or explicit stderr) means the already-owned stderr lane.
    // Explicit invalid dedicated config is an error, never a silent redirect.
    static MetadataBinding resolve(std::optional<int> authorized_fd=std::nullopt){
        if(!authorized_fd||*authorized_fd==2)return MetadataBinding(-1);
        if(*authorized_fd<3)throw std::invalid_argument("metadata must not use stdin/stdout");
        const int fd=::fcntl(*authorized_fd,F_DUPFD_CLOEXEC,3);
        if(fd<0)throw std::system_error(errno,std::generic_category(),"duplicate authorized metadata descriptor");
        MetadataBinding result(fd);
        check(fd);
        return result;
    }
    MetadataBinding(const MetadataBinding&)=delete;
    MetadataBinding& operator=(const MetadataBinding&)=delete;
    MetadataBinding(MetadataBinding&& other) noexcept:owned_(std::exchange(other.owned_,-1)){}
    MetadataBinding& operator=(MetadataBinding&&)=delete;
    ~MetadataBinding(){if(owned_>=0)::close(owned_);}
    bool dedicated()const noexcept{return owned_>=0;}
    int fd()const noexcept{return dedicated()?owned_:2;}
};
}
#endif
