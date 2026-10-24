
#include <lib/base/wrappers.h>
#include <lib/base/internetcheck.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <net/if.h>

#include <curl/curl.h>
#include <curl/easy.h>

DEFINE_REF(eInternetCheck);

// Link state over all eth/wlan adapters. The first adapter with an address used to be the only one
// looked at: with LAN and Wi-Fi both configured and the cable pulled, eth0 is still administratively
// up and keeps its address, so the check stopped at eth0 ("not connected") and never saw the working
// Wi-Fi. Now any adapter that is up, has carrier (IFF_RUNNING) and an address counts.
//   0 = at least one adapter is up, connected and addressed
//   3 = adapters are up and addressed, but none has a link
//   4 = no adapter is up with an address
int checkLinkStatus()
{
	struct ifaddrs *ifaddr, *ifa;
	if (getifaddrs(&ifaddr) != 0)
	{
		eDebug("[Enigma] checkLinkStatus: Failed to get network interfaces.");
		return 4;
	}
	int result = 4;
	for (ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next)
	{
		if (ifa->ifa_addr == nullptr || (ifa->ifa_flags & IFF_LOOPBACK))
			continue;
		if (ifa->ifa_addr->sa_family != AF_INET && ifa->ifa_addr->sa_family != AF_INET6)
			continue;
		if (!(ifa->ifa_flags & IFF_UP) || !(strstr(ifa->ifa_name, "eth") || strstr(ifa->ifa_name, "wlan")))
			continue;
		if (ifa->ifa_addr->sa_family == AF_INET6)
		{
			const struct in6_addr *a6 = &((const struct sockaddr_in6 *)ifa->ifa_addr)->sin6_addr;
			if (IN6_IS_ADDR_LINKLOCAL(a6))  // every up interface has one; it is no proof of a working connection
			{
				if (!(ifa->ifa_flags & IFF_RUNNING) && result == 4)
					result = 3;  // the adapter is up, only the cable / association is missing
				continue;
			}
		}
		if (ifa->ifa_flags & IFF_RUNNING)
		{
			eDebug("[Enigma] checkLinkStatus: Connected network interface: %s.", ifa->ifa_name);
			result = 0;
			break;
		}
		eDebug("[Enigma] checkLinkStatus: Network interface %s is up but has no link.", ifa->ifa_name);
		result = 3;
	}
	freeifaddrs(ifaddr);
	if (result == 4)
		eDebug("[Enigma] checkLinkStatus: No valid active network adapter.");
	return result;
}


size_t curl_ignore_output(void *ptr, size_t size, size_t nmemb, void *stream) // NOSONAR
{
	(void)ptr;
	(void)stream;
	return size * nmemb;
}

int checkInternetAccess(const char *host, int timeout = 3)
{

	int link = checkLinkStatus();
	if (link != 0)
	{
		eDebug("[Enigma] checkInternetAccess: No Active link.");
		return link;
	}

	CURL *curl;
	CURLcode res;
	int ret = 0; // SUCCESS
	curl = curl_easy_init();
	if (curl)
	{
		eDebug("[Enigma] checkInternetAccess: Check host:'%s' with timeout:%d.", host, timeout);
		curl_easy_setopt(curl, CURLOPT_URL, host);
		curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
		curl_easy_setopt(curl, CURLOPT_NOBODY, 1);
		curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, timeout);
		curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &curl_ignore_output);
		while ((res = curl_easy_perform(curl)) != CURLE_OK)
		{
			switch (res)
			{
			case CURLE_COULDNT_RESOLVE_HOST:
				eDebug("[Enigma] checkInternetAccess: Failed to resolve host.");
				ret = 1;
				break;
			case CURLE_COULDNT_CONNECT:
			case CURLE_COULDNT_RESOLVE_PROXY:
				eDebug("[Enigma] checkInternetAccess: Failed.");
				ret = 2;
				break;
			default:
				eDebug("[Enigma] checkInternetAccess: Failed with error (%s).", curl_easy_strerror(res));
				ret = 2;
				break;
			}
			if (ret > 0)
				break;
		}
		curl_easy_cleanup(curl);
	}
	else
	{
		eDebug("[Enigma] checkInternetAccess: Failed to init curl.");
		return 2;
	}
	if (ret == 0)
		eDebug("[Enigma] checkInternetAccess: Success.");
	return ret;
}


//---------------------------------------------------------------------------------------------

eInternetCheck::eInternetCheck():
	m_callback(false),
	m_result(-1),
	m_threadrunning(false),
	msg_thread(this,1,"eInternetCheck_thread"),
	msg_main(eApp,1,"eInternetCheck_main")
{
	CONNECT(msg_thread.recv_msg, eInternetCheck::gotMessage);
	CONNECT(msg_main.recv_msg, eInternetCheck::gotMessage);
}

eInternetCheck::~eInternetCheck()
{
	if (m_threadrunning)
	{
		msg_thread.send(2);
		kill();
	}
}

void eInternetCheck::thread_finished()
{
	m_threadrunning=false;
}

void eInternetCheck::thread()
{
	m_threadrunning=true;
	hasStarted();
	[[maybe_unused]] int ret = nice(4);
	runLoop();
}

void eInternetCheck::gotMessage(const int &msg)
{
	switch (msg)
	{
		case 1:
			m_result = checkInternetAccess(m_host.c_str(), m_timeout);
			msg_main.send(0);
			break;
		case 0:
			if(m_callback)
				callback(m_result);
			break;
		case 2:
			quit(0);
			break;
		default:
			eDebug("[eInternetCheck] unhandled thread message");
	}
}

RESULT eInternetCheck::startThread(const char *host, int timeout, bool async)
{
	m_callback = false;
	if(async && m_threadrunning)
	{
		return 1;
	}
	if(async)
	{
		m_callback = true;
		m_timeout = timeout;
		m_host = host;
		msg_thread.send(1);
		run();
		return 0;
	}
	else
		return checkInternetAccess(host, timeout);
}
