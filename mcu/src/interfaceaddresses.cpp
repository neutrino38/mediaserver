#include "interfaceaddresses.h"

#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/if_addr.h>
#include <net/if.h>
#include <netinet/in.h>
#include <errno.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <functional>
#include <map>

namespace
{

// One netlink dump request; `onMessage` sees every message of the answer.
bool Dump(int type, unsigned char family, const std::function<void(const nlmsghdr*)>& onMessage, std::string& error)
{
	const int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
	if (fd < 0)
	{
		error = std::string("netlink socket: ") + strerror(errno);
		return false;
	}

	struct
	{
		nlmsghdr header;
		rtgenmsg body;
	} request = {};
	request.header.nlmsg_len   = sizeof request;
	request.header.nlmsg_type  = type;
	request.header.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
	request.header.nlmsg_seq   = 1;
	request.body.rtgen_family  = family;

	if (send(fd, &request, sizeof request, 0) < 0)
	{
		error = std::string("netlink request: ") + strerror(errno);
		close(fd);
		return false;
	}

	char buffer[32768];
	bool done = false;
	bool ok = true;

	while (!done && ok)
	{
		const ssize_t len = recv(fd, buffer, sizeof buffer, 0);
		if (len < 0)
		{
			if (errno == EINTR)
				continue;
			error = std::string("netlink answer: ") + strerror(errno);
			ok = false;
			break;
		}

		int remaining = (int)len;
		for (const nlmsghdr* message = (const nlmsghdr*)buffer; NLMSG_OK(message, remaining); message = NLMSG_NEXT(message, remaining))
		{
			if (message->nlmsg_type == NLMSG_DONE)
			{
				done = true;
				break;
			}

			if (message->nlmsg_type == NLMSG_ERROR)
			{
				const nlmsgerr* failure = (const nlmsgerr*)NLMSG_DATA(message);
				error = std::string("netlink: ") + strerror(-failure->error);
				ok = false;
				break;
			}

			onMessage(message);
		}
	}

	close(fd);
	return ok;
}

IPAddress FromBytes(int family, const void* bytes, int index)
{
	sockaddr_storage storage = {};

	if (family == AF_INET)
	{
		sockaddr_in* v4 = (sockaddr_in*)&storage;
		v4->sin_family = AF_INET;
		memcpy(&v4->sin_addr, bytes, sizeof v4->sin_addr);
	}
	else
	{
		sockaddr_in6* v6 = (sockaddr_in6*)&storage;
		v6->sin6_family = AF_INET6;
		memcpy(&v6->sin6_addr, bytes, sizeof v6->sin6_addr);
		if (IN6_IS_ADDR_LINKLOCAL(&v6->sin6_addr))
			v6->sin6_scope_id = index;
	}

	return IPAddress::FromSockaddr((const sockaddr*)&storage);
}

const char* FamilyName(int family)
{
	return family == AF_INET6 ? "IPv6" : "IPv4";
}

// Why a seen address does not count; empty when it does.
std::string Rejection(const InterfaceAddresses::Address& candidate, bool internal)
{
	const IPAddress& address = candidate.address;

	if (!address.IsAnnounceable())
		return "loopback, link-local or multicast";
	if (candidate.tentative)
		return "tentative";
	if (candidate.deprecated)
		return "deprecated";
	if (candidate.temporary)
		return "temporary";
	if (!internal && address.IsUniqueLocalV6())
		return "ULA, not routed on the Internet";

	return "";
}

}

bool InterfaceAddresses::ReadAll(std::vector<Interface>& out, std::string& error)
{
	std::map<int, Interface> byIndex;

	const bool links = Dump(RTM_GETLINK, AF_UNSPEC, [&](const nlmsghdr* message)
	{
		if (message->nlmsg_type != RTM_NEWLINK)
			return;

		const ifinfomsg* link = (const ifinfomsg*)NLMSG_DATA(message);
		Interface& entry = byIndex[link->ifi_index];
		entry.up = (link->ifi_flags & IFF_UP) && (link->ifi_flags & IFF_RUNNING);

		int remaining = IFLA_PAYLOAD(message);
		for (const rtattr* attribute = IFLA_RTA(link); RTA_OK(attribute, remaining); attribute = RTA_NEXT(attribute, remaining))
			if (attribute->rta_type == IFLA_IFNAME)
				entry.name = (const char*)RTA_DATA(attribute);
	}, error);

	if (!links)
		return false;

	const bool addresses = Dump(RTM_GETADDR, AF_UNSPEC, [&](const nlmsghdr* message)
	{
		if (message->nlmsg_type != RTM_NEWADDR)
			return;

		const ifaddrmsg* header = (const ifaddrmsg*)NLMSG_DATA(message);
		if (header->ifa_family != AF_INET && header->ifa_family != AF_INET6)
			return;

		const void* local = nullptr;
		const void* peer = nullptr;
		unsigned flags = header->ifa_flags;

		int remaining = IFA_PAYLOAD(message);
		for (const rtattr* attribute = IFA_RTA(header); RTA_OK(attribute, remaining); attribute = RTA_NEXT(attribute, remaining))
		{
			if (attribute->rta_type == IFA_LOCAL)
				local = RTA_DATA(attribute);
			else if (attribute->rta_type == IFA_ADDRESS)
				peer = RTA_DATA(attribute);
			else if (attribute->rta_type == IFA_FLAGS)
				flags = *(const unsigned*)RTA_DATA(attribute);
		}

		// On a point-to-point link IFA_ADDRESS is the remote end.
		const void* bytes = local ? local : peer;
		if (!bytes)
			return;

		Address entry;
		entry.address = FromBytes(header->ifa_family, bytes, header->ifa_index);
		if (header->ifa_family == AF_INET6)
		{
			// IFA_F_TEMPORARY shares its value with IFA_F_SECONDARY, a plain IPv4 alias.
			entry.temporary  = flags & IFA_F_TEMPORARY;
			entry.deprecated = flags & IFA_F_DEPRECATED;
			entry.tentative  = flags & (IFA_F_TENTATIVE | IFA_F_DADFAILED);
		}

		byIndex[header->ifa_index].addresses.push_back(entry);
	}, error);

	if (!addresses)
		return false;

	out.clear();
	for (auto& indexed : byIndex)
		if (!indexed.second.name.empty())
			out.push_back(std::move(indexed.second));

	return true;
}

bool InterfaceAddresses::Select(const std::vector<Interface>& interfaces, const std::string& name,
                                int family, bool internal, IPAddress& out, std::string& error)
{
	const Interface* found = nullptr;
	for (const Interface& candidate : interfaces)
		if (candidate.name == name)
			found = &candidate;

	if (!found)
	{
		error = "interface " + name + " does not exist";
		return false;
	}

	if (!found->up)
	{
		error = "interface " + name + " is not up";
		return false;
	}

	std::vector<IPAddress> kept;
	std::string seen;

	for (const Address& candidate : found->addresses)
	{
		if (candidate.address.Family() != family)
			continue;

		const std::string reason = Rejection(candidate, internal);
		if (reason.empty())
			kept.push_back(candidate.address);
		else
			seen += (seen.empty() ? "" : "; ") + candidate.address.ToString() + " " + reason;
	}

	if (kept.empty())
	{
		error = "interface " + name + " has no usable " + FamilyName(family) + " address" +
		        (seen.empty() ? std::string() : " (seen: " + seen + ")");
		return false;
	}

	if (kept.size() > 1)
	{
		std::string list;
		for (const IPAddress& address : kept)
			list += (list.empty() ? "" : ", ") + address.ToString();

		error = "interface " + name + " has " + std::to_string(kept.size()) + " usable " +
		        FamilyName(family) + " addresses (" + list + "): choose one with " +
		        (internal ? "internal_ip" : "public_ip");
		return false;
	}

	out = kept.front();
	return true;
}
