use core::ptr;

const ETHERNET_HEADER: usize = 14;
const IPV4_HEADER: usize = 20;
const FRAME_CAPACITY: usize = 1514;
const DHCP_XID: u32 = 0x7454_4C53;
const PING_ID: u16 = 0x5454;
const POLL_LIMIT: usize = 1_000_000;

extern "C" {
    fn rtl8139_is_ready() -> bool;
    fn rtl8139_get_mac(output: *mut u8) -> bool;
    fn rtl8139_send(frame: *const u8, length: usize) -> bool;
    fn rtl8139_receive(output: *mut u8, capacity: usize) -> usize;
    fn usb_net_init() -> bool;
    fn usb_net_is_ready() -> bool;
    fn usb_net_get_mac(output: *mut u8) -> bool;
    fn usb_net_send(frame: *const u8, length: usize) -> bool;
    fn usb_net_receive(output: *mut u8, capacity: usize) -> usize;
}

#[derive(Clone, Copy)]
enum Link {
    None,
    Rtl8139,
    Usb,
}

#[derive(Clone, Copy)]
struct Ipv4Config {
    address: u32,
    mask: u32,
    gateway: u32,
    dns: u32,
    ready: bool,
}

static mut LINK: Link = Link::None;
static mut MAC: [u8; 6] = [0; 6];
static mut CONFIG: Ipv4Config = Ipv4Config {
    address: 0,
    mask: 0,
    gateway: 0,
    dns: 0,
    ready: false,
};
static mut PING_SEQUENCE: u16 = 0;
static mut EPHEMERAL_PORT: u16 = 49152;
static mut DNS_ID: u16 = 0x5400;
static mut TCP_ISN: u32 = 0x1020_3040;
static mut ARP_CACHE_IP: u32 = 0;
static mut ARP_CACHE_MAC: [u8; 6] = [0; 6];

fn checksum(bytes: &[u8]) -> u16 {
    let mut sum = 0u32;
    let mut index = 0;
    while index + 1 < bytes.len() {
        sum += u16::from_be_bytes([bytes[index], bytes[index + 1]]) as u32;
        index += 2;
    }
    if index < bytes.len() {
        sum += (bytes[index] as u32) << 8;
    }
    while sum >> 16 != 0 {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    !(sum as u16)
}

fn read_u16(bytes: &[u8], offset: usize) -> u16 {
    u16::from_be_bytes([bytes[offset], bytes[offset + 1]])
}

fn read_u32(bytes: &[u8], offset: usize) -> u32 {
    u32::from_be_bytes([
        bytes[offset],
        bytes[offset + 1],
        bytes[offset + 2],
        bytes[offset + 3],
    ])
}

fn write_u16(bytes: &mut [u8], offset: usize, value: u16) {
    bytes[offset..offset + 2].copy_from_slice(&value.to_be_bytes());
}

fn write_u32(bytes: &mut [u8], offset: usize, value: u32) {
    bytes[offset..offset + 4].copy_from_slice(&value.to_be_bytes());
}

unsafe fn send_frame(frame: &[u8]) -> bool {
    match LINK {
        Link::Rtl8139 => rtl8139_send(frame.as_ptr(), frame.len()),
        Link::Usb => usb_net_send(frame.as_ptr(), frame.len()),
        Link::None => false,
    }
}

unsafe fn receive_frame(frame: &mut [u8]) -> usize {
    match LINK {
        Link::Rtl8139 => rtl8139_receive(frame.as_mut_ptr(), frame.len()),
        Link::Usb => usb_net_receive(frame.as_mut_ptr(), frame.len()),
        Link::None => 0,
    }
}

unsafe fn local_mac() -> [u8; 6] {
    MAC
}

fn dhcp_packet(request: Option<(u32, u32)>, mac: [u8; 6]) -> ([u8; 342], usize) {
    let mut frame = [0u8; 342];
    frame[..6].fill(0xFF);
    frame[6..12].copy_from_slice(&mac);
    write_u16(&mut frame, 12, 0x0800);

    let ip = ETHERNET_HEADER;
    frame[ip] = 0x45;
    frame[ip + 8] = 64;
    frame[ip + 9] = 17;
    frame[ip + 16..ip + 20].fill(0xFF);

    let udp = ip + IPV4_HEADER;
    write_u16(&mut frame, udp, 68);
    write_u16(&mut frame, udp + 2, 67);

    let bootp = udp + 8;
    frame[bootp] = 1;
    frame[bootp + 1] = 1;
    frame[bootp + 2] = 6;
    write_u32(&mut frame, bootp + 4, DHCP_XID);
    write_u16(&mut frame, bootp + 10, 0x8000);
    frame[bootp + 28..bootp + 34].copy_from_slice(&mac);
    frame[bootp + 236..bootp + 240].copy_from_slice(&[99, 130, 83, 99]);

    let mut option = bootp + 240;
    frame[option..option + 3].copy_from_slice(&[53, 1, if request.is_some() { 3 } else { 1 }]);
    option += 3;
    if let Some((address, server)) = request {
        frame[option..option + 6].copy_from_slice(&[50, 4, 0, 0, 0, 0]);
        frame[option + 2..option + 6].copy_from_slice(&address.to_be_bytes());
        option += 6;
        frame[option..option + 6].copy_from_slice(&[54, 4, 0, 0, 0, 0]);
        frame[option + 2..option + 6].copy_from_slice(&server.to_be_bytes());
        option += 6;
    }
    frame[option..option + 5].copy_from_slice(&[55, 3, 1, 3, 6]);
    option += 5;
    frame[option] = 255;
    option += 1;

    let bootp_len = option - bootp;
    let udp_len = 8 + bootp_len;
    let ip_len = IPV4_HEADER + udp_len;
    write_u16(&mut frame, ip + 2, ip_len as u16);
    let ip_checksum = checksum(&frame[ip..ip + IPV4_HEADER]);
    write_u16(&mut frame, ip + 10, ip_checksum);
    write_u16(&mut frame, udp + 4, udp_len as u16);
    (frame, ETHERNET_HEADER + ip_len)
}

struct DhcpReply {
    message_type: u8,
    address: u32,
    server: u32,
    mask: u32,
    gateway: u32,
    dns: u32,
}

fn parse_dhcp(frame: &[u8], mac: [u8; 6]) -> Option<DhcpReply> {
    if frame.len() < ETHERNET_HEADER + IPV4_HEADER + 8 + 240 || read_u16(frame, 12) != 0x0800 {
        return None;
    }
    let ip = ETHERNET_HEADER;
    if frame[ip] >> 4 != 4 || frame[ip + 9] != 17 {
        return None;
    }
    let ip_header_len = ((frame[ip] & 0x0F) as usize) * 4;
    if ip_header_len < IPV4_HEADER || frame.len() < ip + ip_header_len + 8 {
        return None;
    }
    let udp = ip + ip_header_len;
    if read_u16(frame, udp + 2) != 68 {
        return None;
    }
    if udp > frame.len() || frame.len() - udp < 8 + 240 {
        return None;
    }
    let bootp = udp + 8;
    if frame[bootp] != 2
        || read_u32(frame, bootp + 4) != DHCP_XID
        || frame[bootp + 2] != 6
        || frame[bootp + 28..bootp + 34] != mac
        || frame[bootp + 236..bootp + 240] != [99, 130, 83, 99]
    {
        return None;
    }
    let udp_length = read_u16(frame, udp + 4) as usize;
    if udp_length < 8 + 240 || udp > frame.len() || udp_length > frame.len() - udp {
        return None;
    }

    let mut reply = DhcpReply {
        message_type: 0,
        address: read_u32(frame, bootp + 16),
        server: 0,
        mask: 0,
        gateway: 0,
        dns: 0,
    };
    let options = bootp + 240;
    let end = udp + udp_length;
    let mut index = options;
    while index < end {
        let tag = frame[index];
        index += 1;
        if tag == 0 {
            continue;
        }
        if tag == 255 {
            break;
        }
        if index >= end {
            return None;
        }
        let length = frame[index] as usize;
        index += 1;
        if length > end - index {
            return None;
        }
        match (tag, length) {
            (53, 1) => reply.message_type = frame[index],
            (54, 4) => reply.server = read_u32(frame, index),
            (1, 4) => reply.mask = read_u32(frame, index),
            (3, length) if length >= 4 => reply.gateway = read_u32(frame, index),
            (6, length) if length >= 4 => reply.dns = read_u32(frame, index),
            _ => {}
        }
        index += length;
    }
    Some(reply)
}

unsafe fn obtain_address() -> bool {
    if CONFIG.ready {
        return true;
    }
    let mac = local_mac();
    let (discover, discover_len) = dhcp_packet(None, mac);
    if !send_frame(&discover[..discover_len]) {
        return false;
    }

    let mut received = [0u8; FRAME_CAPACITY];
    let mut offer = None;
    for _ in 0..POLL_LIMIT {
        let length = receive_frame(&mut received);
        if length != 0 {
            if let Some(reply) = parse_dhcp(&received[..length], mac) {
                if reply.message_type == 2 && reply.address != 0 && reply.server != 0 {
                    offer = Some(reply);
                    break;
                }
            }
        }
        core::hint::spin_loop();
    }
    let offer = match offer {
        Some(offer) => offer,
        None => return false,
    };

    let (request, request_len) = dhcp_packet(Some((offer.address, offer.server)), mac);
    if !send_frame(&request[..request_len]) {
        return false;
    }
    let mut acknowledged = None;
    for _ in 0..POLL_LIMIT {
        let length = receive_frame(&mut received);
        if length != 0 {
            if let Some(reply) = parse_dhcp(&received[..length], mac) {
                if reply.message_type == 5 && reply.address == offer.address {
                    acknowledged = Some(reply);
                    break;
                }
            }
        }
        core::hint::spin_loop();
    }
    let ack = match acknowledged {
        Some(ack) => ack,
        None => return false,
    };
    let gateway = if ack.gateway == 0 {
        offer.server
    } else {
        ack.gateway
    };
    let dns = if ack.dns != 0 {
        ack.dns
    } else if offer.dns != 0 {
        offer.dns
    } else {
        gateway
    };
    CONFIG = Ipv4Config {
        address: ack.address,
        mask: if ack.mask == 0 { 0xFFFF_FF00 } else { ack.mask },
        gateway,
        dns,
        ready: true,
    };
    true
}

unsafe fn resolve_mac(address: u32, mac: [u8; 6], local_ip: u32) -> Option<[u8; 6]> {
    let mut request = [0u8; 42];
    request[..6].fill(0xFF);
    request[6..12].copy_from_slice(&mac);
    write_u16(&mut request, 12, 0x0806);
    write_u16(&mut request, 14, 1);
    write_u16(&mut request, 16, 0x0800);
    request[18] = 6;
    request[19] = 4;
    write_u16(&mut request, 20, 1);
    request[22..28].copy_from_slice(&mac);
    request[28..32].copy_from_slice(&local_ip.to_be_bytes());
    request[38..42].copy_from_slice(&address.to_be_bytes());
    if !send_frame(&request) {
        return None;
    }

    let mut received = [0u8; FRAME_CAPACITY];
    for _ in 0..POLL_LIMIT {
        let length = receive_frame(&mut received);
        if length >= 42
            && read_u16(&received, 12) == 0x0806
            && read_u16(&received, 20) == 2
            && read_u32(&received, 28) == address
            && read_u32(&received, 38) == local_ip
        {
            let mut result = [0u8; 6];
            result.copy_from_slice(&received[22..28]);
            return Some(result);
        }
        core::hint::spin_loop();
    }
    None
}

unsafe fn send_ipv4(
    destination_mac: [u8; 6],
    source_ip: u32,
    destination_ip: u32,
    protocol: u8,
    payload: &[u8],
) -> bool {
    let length = ETHERNET_HEADER + IPV4_HEADER + payload.len();
    if length > FRAME_CAPACITY {
        return false;
    }
    let mut frame = [0u8; FRAME_CAPACITY];
    frame[..6].copy_from_slice(&destination_mac);
    frame[6..12].copy_from_slice(&local_mac());
    write_u16(&mut frame, 12, 0x0800);
    let ip = ETHERNET_HEADER;
    frame[ip] = 0x45;
    write_u16(&mut frame, ip + 2, (IPV4_HEADER + payload.len()) as u16);
    frame[ip + 8] = 64;
    frame[ip + 9] = protocol;
    write_u32(&mut frame, ip + 12, source_ip);
    write_u32(&mut frame, ip + 16, destination_ip);
    let ip_checksum = checksum(&frame[ip..ip + IPV4_HEADER]);
    write_u16(&mut frame, ip + 10, ip_checksum);
    frame[ip + IPV4_HEADER..length].copy_from_slice(payload);
    send_frame(&frame[..length])
}

fn is_echo_reply(frame: &[u8], target: u32, local_ip: u32, sequence: u16) -> bool {
    if frame.len() < ETHERNET_HEADER + IPV4_HEADER + 8 || read_u16(frame, 12) != 0x0800 {
        return false;
    }
    let ip = ETHERNET_HEADER;
    if frame[ip] >> 4 != 4 || frame[ip + 9] != 1 {
        return false;
    }
    let header_len = ((frame[ip] & 0x0F) as usize) * 4;
    if header_len < IPV4_HEADER || frame.len() < ip + header_len + 8 {
        return false;
    }
    let total_len = read_u16(frame, ip + 2) as usize;
    if total_len < header_len + 8 || total_len > frame.len() - ip {
        return false;
    }
    let icmp = ip + header_len;
    frame[icmp] == 0
        && read_u32(frame, ip + 12) == target
        && read_u32(frame, ip + 16) == local_ip
        && read_u16(frame, icmp + 4) == PING_ID
        && read_u16(frame, icmp + 6) == sequence
}

#[no_mangle]
pub extern "C" fn network_init() -> bool {
    unsafe {
        if rtl8139_is_ready() {
            if rtl8139_get_mac(ptr::addr_of_mut!(MAC).cast::<u8>()) {
                LINK = Link::Rtl8139;
                return true;
            }
        }
        if usb_net_init()
            && usb_net_is_ready()
            && usb_net_get_mac(ptr::addr_of_mut!(MAC).cast::<u8>())
        {
            LINK = Link::Usb;
            return true;
        }
        LINK = Link::None;
        false
    }
}

#[no_mangle]
pub extern "C" fn network_ping_ipv4(target: u32) -> bool {
    if target == 0 || target == u32::MAX {
        return false;
    }
    unsafe {
        if matches!(LINK, Link::None) || !obtain_address() {
            return false;
        }
        let config = CONFIG;
        let next_hop = if target & config.mask == config.address & config.mask {
            target
        } else {
            config.gateway
        };
        let destination_mac = match resolve_mac(next_hop, local_mac(), config.address) {
            Some(mac) => mac,
            None => return false,
        };

        PING_SEQUENCE = PING_SEQUENCE.wrapping_add(1);
        let sequence = PING_SEQUENCE;
        let mut echo = [0u8; 8];
        echo[0] = 8;
        write_u16(&mut echo, 4, PING_ID);
        write_u16(&mut echo, 6, sequence);
        let icmp_checksum = checksum(&echo);
        write_u16(&mut echo, 2, icmp_checksum);
        if !send_ipv4(destination_mac, config.address, target, 1, &echo) {
            return false;
        }

        let mut received = [0u8; FRAME_CAPACITY];
        for _ in 0..POLL_LIMIT {
            let length = receive_frame(&mut received);
            if length != 0 && is_echo_reply(&received[..length], target, config.address, sequence) {
                return true;
            }
            core::hint::spin_loop();
        }
        false
    }
}

fn transport_checksum(source_ip: u32, destination_ip: u32, protocol: u8, segment: &[u8]) -> u16 {
    let mut sum = 0u32;
    let src = source_ip.to_be_bytes();
    let dst = destination_ip.to_be_bytes();
    sum += u16::from_be_bytes([src[0], src[1]]) as u32;
    sum += u16::from_be_bytes([src[2], src[3]]) as u32;
    sum += u16::from_be_bytes([dst[0], dst[1]]) as u32;
    sum += u16::from_be_bytes([dst[2], dst[3]]) as u32;
    sum += protocol as u32;
    sum += segment.len() as u32;

    let mut index = 0;
    while index + 1 < segment.len() {
        sum += u16::from_be_bytes([segment[index], segment[index + 1]]) as u32;
        index += 2;
    }
    if index < segment.len() {
        sum += (segment[index] as u32) << 8;
    }
    while sum >> 16 != 0 {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    !(sum as u16)
}

unsafe fn handle_arp_request(frame: &[u8], mac: [u8; 6], local_ip: u32) {
    if frame.len() < 42
        || read_u16(frame, 12) != 0x0806
        || read_u16(frame, 20) != 1
        || read_u32(frame, 38) != local_ip
    {
        return;
    }
    let mut reply = [0u8; 42];
    reply[..6].copy_from_slice(&frame[6..12]);
    reply[6..12].copy_from_slice(&mac);
    write_u16(&mut reply, 12, 0x0806);
    write_u16(&mut reply, 14, 1);
    write_u16(&mut reply, 16, 0x0800);
    reply[18] = 6;
    reply[19] = 4;
    write_u16(&mut reply, 20, 2);
    reply[22..28].copy_from_slice(&mac);
    reply[28..32].copy_from_slice(&local_ip.to_be_bytes());
    reply[32..38].copy_from_slice(&frame[22..28]);
    reply[38..42].copy_from_slice(&frame[28..32]);
    let _ = send_frame(&reply);
}

unsafe fn next_hop_mac(target: u32) -> Option<[u8; 6]> {
    let config = CONFIG;
    let next_hop = if target & config.mask == config.address & config.mask {
        target
    } else {
        config.gateway
    };
    if ARP_CACHE_IP == next_hop && next_hop != 0 {
        return Some(ARP_CACHE_MAC);
    }
    let resolved = resolve_mac(next_hop, local_mac(), config.address)?;
    ARP_CACHE_IP = next_hop;
    ARP_CACHE_MAC = resolved;
    Some(resolved)
}

fn parse_ipv4_bytes(text: &[u8]) -> Option<u32> {
    if text.is_empty() {
        return None;
    }
    let mut octets = [0u8; 4];
    let mut octet_index = 0usize;
    let mut value = 0u32;
    let mut digits = 0usize;

    for &byte in text {
        if byte == b'.' {
            if digits == 0 || octet_index >= 3 {
                return None;
            }
            octets[octet_index] = value as u8;
            octet_index += 1;
            value = 0;
            digits = 0;
        } else if byte >= b'0' && byte <= b'9' {
            value = value * 10 + (byte - b'0') as u32;
            if value > 255 {
                return None;
            }
            digits += 1;
        } else {
            return None;
        }
    }
    if digits == 0 || octet_index != 3 {
        return None;
    }
    octets[3] = value as u8;
    Some(u32::from_be_bytes(octets))
}

unsafe fn send_udp(
    destination_mac: [u8; 6],
    source_ip: u32,
    destination_ip: u32,
    source_port: u16,
    destination_port: u16,
    payload: &[u8],
) -> bool {
    let udp_len = 8 + payload.len();
    if ETHERNET_HEADER + IPV4_HEADER + udp_len > FRAME_CAPACITY {
        return false;
    }
    let mut segment = [0u8; FRAME_CAPACITY - ETHERNET_HEADER - IPV4_HEADER];
    write_u16(&mut segment, 0, source_port);
    write_u16(&mut segment, 2, destination_port);
    write_u16(&mut segment, 4, udp_len as u16);
    segment[8..udp_len].copy_from_slice(payload);
    let sum = transport_checksum(source_ip, destination_ip, 17, &segment[..udp_len]);
    write_u16(&mut segment, 6, if sum == 0 { 0xFFFF } else { sum });
    send_ipv4(destination_mac, source_ip, destination_ip, 17, &segment[..udp_len])
}

fn skip_dns_name(packet: &[u8], mut offset: usize) -> Option<usize> {
    let mut jumps = 0usize;
    while offset < packet.len() {
        let len = packet[offset];
        if len == 0 {
            return Some(offset + 1);
        }
        if len & 0xC0 == 0xC0 {
            if offset + 1 >= packet.len() || jumps > 8 {
                return None;
            }
            let _ = jumps;
            jumps += 1;
            return Some(offset + 2);
        }
        let label_len = len as usize;
        offset += 1;
        if label_len > packet.len() - offset {
            return None;
        }
        offset += label_len;
    }
    None
}

fn parse_dns_reply(frame: &[u8], local_ip: u32, local_port: u16, id: u16) -> Option<u32> {
    if frame.len() < ETHERNET_HEADER + IPV4_HEADER + 8 + 12 || read_u16(frame, 12) != 0x0800 {
        return None;
    }
    let ip = ETHERNET_HEADER;
    if frame[ip] >> 4 != 4 || frame[ip + 9] != 17 || read_u32(frame, ip + 16) != local_ip {
        return None;
    }
    let ip_len = ((frame[ip] & 0x0F) as usize) * 4;
    if ip_len < IPV4_HEADER || frame.len() < ip + ip_len + 8 + 12 {
        return None;
    }
    let udp = ip + ip_len;
    if read_u16(frame, udp) != 53 || read_u16(frame, udp + 2) != local_port {
        return None;
    }
    let udp_len = read_u16(frame, udp + 4) as usize;
    if udp_len < 8 + 12 || udp_len > frame.len() - udp {
        return None;
    }
    let dns = &frame[udp + 8..udp + udp_len];
    if read_u16(dns, 0) != id || (read_u16(dns, 2) & 0x800F) != 0x8000 {
        return None;
    }
    let qdcount = read_u16(dns, 4);
    let ancount = read_u16(dns, 6);
    let mut offset = 12usize;
    for _ in 0..qdcount {
        offset = skip_dns_name(dns, offset)?;
        if offset + 4 > dns.len() {
            return None;
        }
        offset += 4;
    }
    for _ in 0..ancount {
        offset = skip_dns_name(dns, offset)?;
        if offset + 10 > dns.len() {
            return None;
        }
        let rtype = read_u16(dns, offset);
        let rclass = read_u16(dns, offset + 2);
        let rdlength = read_u16(dns, offset + 8) as usize;
        offset += 10;
        if offset + rdlength > dns.len() {
            return None;
        }
        if rtype == 1 && rclass == 1 && rdlength == 4 {
            return Some(read_u32(dns, offset));
        }
        offset += rdlength;
    }
    None
}

unsafe fn resolve_host(host: &[u8]) -> Option<u32> {
    if let Some(ip) = parse_ipv4_bytes(host) {
        return Some(ip);
    }
    if host.is_empty() || host.len() > 200 {
        return None;
    }
    let config = CONFIG;
    if config.dns == 0 {
        return None;
    }
    let dns_mac = next_hop_mac(config.dns)?;

    DNS_ID = DNS_ID.wrapping_add(1);
    let id = DNS_ID;
    EPHEMERAL_PORT = if EPHEMERAL_PORT >= 65000 { 49152 } else { EPHEMERAL_PORT + 1 };
    let local_port = EPHEMERAL_PORT;

    let mut query = [0u8; 256];
    write_u16(&mut query, 0, id);
    write_u16(&mut query, 2, 0x0100);
    write_u16(&mut query, 4, 1);

    let mut qlen = 12usize;
    let mut start = 0usize;
    while start < host.len() {
        let mut end = start;
        while end < host.len() && host[end] != b'.' {
            end += 1;
        }
        let label_len = end - start;
        if label_len == 0 || label_len > 63 || qlen + 1 + label_len + 5 > query.len() {
            return None;
        }
        query[qlen] = label_len as u8;
        qlen += 1;
        query[qlen..qlen + label_len].copy_from_slice(&host[start..end]);
        qlen += label_len;
        start = end + 1;
    }
    query[qlen] = 0;
    qlen += 1;
    write_u16(&mut query, qlen, 1);
    write_u16(&mut query, qlen + 2, 1);
    qlen += 4;

    if !send_udp(dns_mac, config.address, config.dns, local_port, 53, &query[..qlen]) {
        return None;
    }

    let mac = local_mac();
    let mut received = [0u8; FRAME_CAPACITY];
    for _ in 0..POLL_LIMIT {
        let length = receive_frame(&mut received);
        if length != 0 {
            handle_arp_request(&received[..length], mac, config.address);
            if let Some(ip) = parse_dns_reply(&received[..length], config.address, local_port, id) {
                return Some(ip);
            }
        }
        core::hint::spin_loop();
    }
    None
}

unsafe fn send_tcp_segment(
    destination_mac: [u8; 6],
    source_ip: u32,
    destination_ip: u32,
    source_port: u16,
    destination_port: u16,
    seq: u32,
    ack: u32,
    flags: u8,
    payload: &[u8],
) -> bool {
    let tcp_len = 20 + payload.len();
    if ETHERNET_HEADER + IPV4_HEADER + tcp_len > FRAME_CAPACITY {
        return false;
    }
    let mut segment = [0u8; FRAME_CAPACITY - ETHERNET_HEADER - IPV4_HEADER];
    write_u16(&mut segment, 0, source_port);
    write_u16(&mut segment, 2, destination_port);
    write_u32(&mut segment, 4, seq);
    write_u32(&mut segment, 8, ack);
    segment[12] = 0x50;
    segment[13] = flags;
    write_u16(&mut segment, 14, 4096);
    segment[20..tcp_len].copy_from_slice(payload);
    let sum = transport_checksum(source_ip, destination_ip, 6, &segment[..tcp_len]);
    write_u16(&mut segment, 16, sum);
    send_ipv4(destination_mac, source_ip, destination_ip, 6, &segment[..tcp_len])
}

struct TcpSegment<'a> {
    seq: u32,
    ack: u32,
    flags: u8,
    payload: &'a [u8],
}

fn parse_tcp_segment<'a>(
    frame: &'a [u8],
    remote_ip: u32,
    remote_port: u16,
    local_ip: u32,
    local_port: u16,
) -> Option<TcpSegment<'a>> {
    if frame.len() < ETHERNET_HEADER + IPV4_HEADER + 20 || read_u16(frame, 12) != 0x0800 {
        return None;
    }
    let ip = ETHERNET_HEADER;
    if frame[ip] >> 4 != 4
        || frame[ip + 9] != 6
        || read_u32(frame, ip + 12) != remote_ip
        || read_u32(frame, ip + 16) != local_ip
    {
        return None;
    }
    let ip_header_len = ((frame[ip] & 0x0F) as usize) * 4;
    let total_len = read_u16(frame, ip + 2) as usize;
    if ip_header_len < IPV4_HEADER
        || total_len < ip_header_len + 20
        || total_len > frame.len() - ip
    {
        return None;
    }
    let tcp = ip + ip_header_len;
    if read_u16(frame, tcp) != remote_port || read_u16(frame, tcp + 2) != local_port {
        return None;
    }
    let data_offset = ((frame[tcp + 12] >> 4) as usize) * 4;
    if data_offset < 20 || ip_header_len + data_offset > total_len {
        return None;
    }
    Some(TcpSegment {
        seq: read_u32(frame, tcp + 4),
        ack: read_u32(frame, tcp + 8),
        flags: frame[tcp + 13],
        payload: &frame[tcp + data_offset..ip + total_len],
    })
}

fn find_header_end(bytes: &[u8]) -> Option<usize> {
    if bytes.len() < 4 {
        return None;
    }
    for i in 0..=bytes.len() - 4 {
        if &bytes[i..i + 4] == b"\r\n\r\n" {
            return Some(i + 4);
        }
    }
    None
}

unsafe fn tcp_http_get(
    dest_ip: u32,
    dest_port: u16,
    host: &[u8],
    path: &[u8],
    output: &mut [u8],
) -> Option<usize> {
    let config = CONFIG;
    let mac = local_mac();
    let dest_mac = next_hop_mac(dest_ip)?;

    EPHEMERAL_PORT = if EPHEMERAL_PORT >= 65000 { 49152 } else { EPHEMERAL_PORT + 1 };
    let local_port = EPHEMERAL_PORT;
    TCP_ISN = TCP_ISN.wrapping_add(0x0101_0101);
    let mut client_seq = TCP_ISN;

    if !send_tcp_segment(
        dest_mac,
        config.address,
        dest_ip,
        local_port,
        dest_port,
        client_seq,
        0,
        0x02,
        &[],
    ) {
        return None;
    }

    let mut received = [0u8; FRAME_CAPACITY];
    let mut server_seq = 0u32;
    let mut connected = false;
    for _ in 0..POLL_LIMIT {
        let length = receive_frame(&mut received);
        if length != 0 {
            handle_arp_request(&received[..length], mac, config.address);
            if let Some(seg) =
                parse_tcp_segment(&received[..length], dest_ip, dest_port, config.address, local_port)
            {
                if seg.flags & 0x04 != 0 {
                    return None;
                }
                if (seg.flags & 0x12) == 0x12 && seg.ack == client_seq.wrapping_add(1) {
                    client_seq = client_seq.wrapping_add(1);
                    server_seq = seg.seq.wrapping_add(1);
                    connected = true;
                    break;
                }
            }
        }
        core::hint::spin_loop();
    }
    if !connected {
        return None;
    }

    let _ = send_tcp_segment(
        dest_mac,
        config.address,
        dest_ip,
        local_port,
        dest_port,
        client_seq,
        server_seq,
        0x10,
        &[],
    );

    let mut req = [0u8; 512];
    let mut req_len = 0usize;
    let parts: [&[u8]; 5] = [
        b"GET ",
        path,
        b" HTTP/1.1\r\nHost: ",
        host,
        b"\r\nUser-Agent: ttlOS/0.1\r\nAccept: text/html,*/*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
    ];
    for part in parts {
        if req_len + part.len() > req.len() {
            return None;
        }
        req[req_len..req_len + part.len()].copy_from_slice(part);
        req_len += part.len();
    }

    if !send_tcp_segment(
        dest_mac,
        config.address,
        dest_ip,
        local_port,
        dest_port,
        client_seq,
        server_seq,
        0x18,
        &req[..req_len],
    ) {
        return None;
    }
    client_seq = client_seq.wrapping_add(req_len as u32);

    let mut total = 0usize;
    let mut idle_polls = 0usize;
    for _ in 0..(POLL_LIMIT * 2) {
        let length = receive_frame(&mut received);
        if length == 0 {
            if total > 0 {
                idle_polls += 1;
                if idle_polls > 250_000 {
                    break;
                }
            }
            core::hint::spin_loop();
            continue;
        }
        handle_arp_request(&received[..length], mac, config.address);
        if let Some(seg) =
            parse_tcp_segment(&received[..length], dest_ip, dest_port, config.address, local_port)
        {
            idle_polls = 0;
            if !seg.payload.is_empty() {
                if seg.seq == server_seq {
                    let space = output.len().saturating_sub(total);
                    let copy_len = if seg.payload.len() < space {
                        seg.payload.len()
                    } else {
                        space
                    };
                    output[total..total + copy_len].copy_from_slice(&seg.payload[..copy_len]);
                    total += copy_len;
                    server_seq = server_seq.wrapping_add(seg.payload.len() as u32);
                }
                let _ = send_tcp_segment(
                    dest_mac,
                    config.address,
                    dest_ip,
                    local_port,
                    dest_port,
                    client_seq,
                    server_seq,
                    0x10,
                    &[],
                );
            }
            if seg.flags & 0x01 != 0 {
                if seg.seq == server_seq {
                    server_seq = server_seq.wrapping_add(1);
                }
                let _ = send_tcp_segment(
                    dest_mac,
                    config.address,
                    dest_ip,
                    local_port,
                    dest_port,
                    client_seq,
                    server_seq,
                    0x11,
                    &[],
                );
                break;
            }
            if seg.flags & 0x04 != 0 {
                break;
            }
        }
    }

    if total == 0 {
        return None;
    }
    Some(total)
}

struct TcpStream {
    dest_ip: u32,
    dest_port: u16,
    dest_mac: [u8; 6],
    local_ip: u32,
    local_port: u16,
    local_mac: [u8; 6],
    client_seq: u32,
    server_seq: u32,
    closed: bool,
}

impl TcpStream {
    unsafe fn connect(dest_ip: u32, dest_port: u16) -> Option<Self> {
        let config = CONFIG;
        let mac = local_mac();
        let dest_mac = next_hop_mac(dest_ip)?;

        EPHEMERAL_PORT = if EPHEMERAL_PORT >= 65000 { 49152 } else { EPHEMERAL_PORT + 1 };
        let local_port = EPHEMERAL_PORT;
        TCP_ISN = TCP_ISN.wrapping_add(0x0101_0101);
        let mut client_seq = TCP_ISN;

        if !send_tcp_segment(
            dest_mac,
            config.address,
            dest_ip,
            local_port,
            dest_port,
            client_seq,
            0,
            0x02,
            &[],
        ) {
            return None;
        }

        let mut received = [0u8; FRAME_CAPACITY];
        let mut server_seq = 0u32;
        let mut connected = false;
        for _ in 0..POLL_LIMIT {
            let length = receive_frame(&mut received);
            if length != 0 {
                handle_arp_request(&received[..length], mac, config.address);
                if let Some(seg) =
                    parse_tcp_segment(&received[..length], dest_ip, dest_port, config.address, local_port)
                {
                    if seg.flags & 0x04 != 0 {
                        return None;
                    }
                    if (seg.flags & 0x12) == 0x12 && seg.ack == client_seq.wrapping_add(1) {
                        client_seq = client_seq.wrapping_add(1);
                        server_seq = seg.seq.wrapping_add(1);
                        connected = true;
                        break;
                    }
                }
            }
            core::hint::spin_loop();
        }
        if !connected {
            return None;
        }

        let _ = send_tcp_segment(
            dest_mac,
            config.address,
            dest_ip,
            local_port,
            dest_port,
            client_seq,
            server_seq,
            0x10,
            &[],
        );

        Some(Self {
            dest_ip,
            dest_port,
            dest_mac,
            local_ip: config.address,
            local_port,
            local_mac: mac,
            client_seq,
            server_seq,
            closed: false,
        })
    }

    fn close(&mut self) {
        if !self.closed {
            unsafe {
                let _ = send_tcp_segment(
                    self.dest_mac,
                    self.local_ip,
                    self.dest_ip,
                    self.local_port,
                    self.dest_port,
                    self.client_seq,
                    self.server_seq,
                    0x11,
                    &[],
                );
            }
            self.closed = true;
        }
    }
}

impl crate::tls::Transport for TcpStream {
    fn write_all(&mut self, data: &[u8]) -> bool {
        let mut offset = 0usize;
        while offset < data.len() {
            let chunk = (data.len() - offset).min(1400);
            let ok = unsafe {
                send_tcp_segment(
                    self.dest_mac,
                    self.local_ip,
                    self.dest_ip,
                    self.local_port,
                    self.dest_port,
                    self.client_seq,
                    self.server_seq,
                    0x18,
                    &data[offset..offset + chunk],
                )
            };
            if !ok {
                return false;
            }
            self.client_seq = self.client_seq.wrapping_add(chunk as u32);
            offset += chunk;
        }
        true
    }

    fn read_some(&mut self, buf: &mut [u8]) -> Option<usize> {
        if self.closed {
            return Some(0);
        }
        let mut received = [0u8; FRAME_CAPACITY];
        let mut total = 0usize;
        let mut idle = 0usize;
        for _ in 0..(POLL_LIMIT * 2) {
            let length = unsafe { receive_frame(&mut received) };
            if length == 0 {
                if total > 0 {
                    idle += 1;
                    if idle > 600_000 {
                        return Some(total);
                    }
                }
                core::hint::spin_loop();
                continue;
            }
            unsafe {
                handle_arp_request(&received[..length], self.local_mac, self.local_ip);
            }
            if let Some(seg) = parse_tcp_segment(
                &received[..length],
                self.dest_ip,
                self.dest_port,
                self.local_ip,
                self.local_port,
            ) {
                idle = 0;
                if !seg.payload.is_empty() {
                    if seg.seq == self.server_seq {
                        let space = buf.len().saturating_sub(total);
                        let copy = seg.payload.len().min(space);
                        buf[total..total + copy].copy_from_slice(&seg.payload[..copy]);
                        total += copy;
                        self.server_seq = self.server_seq.wrapping_add(seg.payload.len() as u32);
                    }
                    unsafe {
                        let _ = send_tcp_segment(
                            self.dest_mac,
                            self.local_ip,
                            self.dest_ip,
                            self.local_port,
                            self.dest_port,
                            self.client_seq,
                            self.server_seq,
                            0x10,
                            &[],
                        );
                    }
                    if total == buf.len() {
                        return Some(total);
                    }
                }
                if seg.flags & 0x01 != 0 {
                    if seg.seq == self.server_seq {
                        self.server_seq = self.server_seq.wrapping_add(1);
                    }
                    unsafe {
                        let _ = send_tcp_segment(
                            self.dest_mac,
                            self.local_ip,
                            self.dest_ip,
                            self.local_port,
                            self.dest_port,
                            self.client_seq,
                            self.server_seq,
                            0x11,
                            &[],
                        );
                    }
                    self.closed = true;
                    return Some(total);
                }
                if seg.flags & 0x04 != 0 {
                    self.closed = true;
                    return Some(total);
                }
            }
        }
        if total > 0 { Some(total) } else { None }
    }
}

unsafe fn tcp_https_get(
    dest_ip: u32,
    dest_port: u16,
    host: &[u8],
    path: &[u8],
    output: &mut [u8],
) -> Option<usize> {
    let mut stream = TcpStream::connect(dest_ip, dest_port)?;
    let total = crate::tls::tls_http_get(&mut stream, host, path, output);
    stream.close();
    let total = total?;
    if total == 0 {
        return None;
    }
    Some(total)
}

fn eq_ignore_ascii_case(a: &[u8], b: &[u8]) -> bool {
    if a.len() != b.len() {
        return false;
    }
    for i in 0..a.len() {
        let ca = if a[i] >= b'A' && a[i] <= b'Z' { a[i] + 32 } else { a[i] };
        let cb = if b[i] >= b'A' && b[i] <= b'Z' { b[i] + 32 } else { b[i] };
        if ca != cb {
            return false;
        }
    }
    true
}

fn parse_http_status(headers: &[u8]) -> u16 {
    let mut i = 0usize;
    while i < headers.len() && headers[i] != b' ' {
        i += 1;
    }
    while i < headers.len() && headers[i] == b' ' {
        i += 1;
    }
    let mut code = 0u16;
    for _ in 0..3 {
        if i < headers.len() && headers[i] >= b'0' && headers[i] <= b'9' {
            code = code * 10 + (headers[i] - b'0') as u16;
            i += 1;
        }
    }
    code
}

fn find_header_value<'a>(headers: &'a [u8], name: &[u8]) -> Option<&'a [u8]> {
    let mut pos = 0usize;
    while pos < headers.len() {
        let mut end = pos;
        while end < headers.len() && headers[end] != b'\n' {
            end += 1;
        }
        let mut line = &headers[pos..end];
        if line.ends_with(b"\r") {
            line = &line[..line.len() - 1];
        }
        if let Some(colon) = line.iter().position(|&b| b == b':') {
            if eq_ignore_ascii_case(&line[..colon], name) {
                let mut val = &line[colon + 1..];
                while !val.is_empty() && (val[0] == b' ' || val[0] == b'\t') {
                    val = &val[1..];
                }
                return Some(val);
            }
        }
        pos = end + 1;
    }
    None
}

fn decode_chunked_in_place(buf: &mut [u8], len: usize) -> usize {
    let mut read_pos = 0usize;
    let mut write_pos = 0usize;
    while read_pos < len {
        let mut line_end = read_pos;
        while line_end < len && buf[line_end] != b'\n' {
            line_end += 1;
        }
        let mut chunk_size = 0usize;
        let mut has_digit = false;
        for i in read_pos..line_end {
            let b = buf[i];
            if b == b';' || b == b'\r' {
                break;
            }
            let d = if b >= b'0' && b <= b'9' {
                (b - b'0') as usize
            } else if b >= b'a' && b <= b'f' {
                (b - b'a' + 10) as usize
            } else if b >= b'A' && b <= b'F' {
                (b - b'A' + 10) as usize
            } else {
                return write_pos;
            };
            chunk_size = chunk_size * 16 + d;
            has_digit = true;
        }
        if !has_digit {
            break;
        }
        read_pos = if line_end < len { line_end + 1 } else { len };
        if chunk_size == 0 {
            break;
        }
        let avail = len.saturating_sub(read_pos);
        let take = chunk_size.min(avail);
        if write_pos != read_pos {
            buf.copy_within(read_pos..read_pos + take, write_pos);
        }
        write_pos += take;
        read_pos += take;
        if read_pos < len && buf[read_pos] == b'\r' {
            read_pos += 1;
        }
        if read_pos < len && buf[read_pos] == b'\n' {
            read_pos += 1;
        }
    }
    write_pos
}

#[no_mangle]
pub extern "C" fn network_is_ready() -> bool {
    unsafe { !matches!(LINK, Link::None) }
}

#[no_mangle]
pub extern "C" fn network_resolve_ipv4(host: *const u8, out_address: *mut u32) -> bool {
    if host.is_null() || out_address.is_null() {
        return false;
    }
    let mut len = 0usize;
    unsafe {
        while len < 255 && *host.add(len) != 0 {
            len += 1;
        }
        let host_slice = core::slice::from_raw_parts(host, len);
        if matches!(LINK, Link::None) || !obtain_address() {
            return false;
        }
        match resolve_host(host_slice) {
            Some(ip) => {
                *out_address = ip;
                true
            }
            None => false,
        }
    }
}

#[no_mangle]
pub extern "C" fn network_http_get(
    url: *const u8,
    output: *mut u8,
    capacity: usize,
    out_length: *mut usize,
) -> bool {
    if url.is_null() || output.is_null() || capacity == 0 || out_length.is_null() {
        return false;
    }
    unsafe {
        *out_length = 0;
        if matches!(LINK, Link::None) || !obtain_address() {
            return false;
        }
        let mut url_len = 0usize;
        while url_len < 255 && *url.add(url_len) != 0 {
            url_len += 1;
        }
        let out_slice = core::slice::from_raw_parts_mut(output, capacity);
        let mut current_url = [0u8; 256];
        let copy0 = url_len.min(255);
        current_url[..copy0].copy_from_slice(&core::slice::from_raw_parts(url, copy0));
        let mut cur_len = copy0;

        for _redirect in 0..4 {
            let mut rest = &current_url[..cur_len];
            let mut use_tls = false;
            if rest.starts_with(b"http://") {
                rest = &rest[7..];
            } else if rest.starts_with(b"https://") {
                rest = &rest[8..];
                use_tls = true;
            }
            if rest.is_empty() {
                return false;
            }
            let mut slash = 0usize;
            while slash < rest.len() && rest[slash] != b'/' {
                slash += 1;
            }
            let host_port = &rest[..slash];
            let path = if slash < rest.len() { &rest[slash..] } else { b"/" };
            let mut colon = 0usize;
            while colon < host_port.len() && host_port[colon] != b':' {
                colon += 1;
            }
            let host = &host_port[..colon];
            let mut port = if use_tls { 443u16 } else { 80u16 };
            if colon < host_port.len() {
                let port_bytes = &host_port[colon + 1..];
                if port_bytes.is_empty() {
                    return false;
                }
                let mut val = 0u32;
                for &b in port_bytes {
                    if b < b'0' || b > b'9' {
                        return false;
                    }
                    val = val * 10 + (b - b'0') as u32;
                    if val > 65535 {
                        return false;
                    }
                }
                if val == 0 {
                    return false;
                }
                port = val as u16;
            }
            let dest_ip = match resolve_host(host) {
                Some(ip) => ip,
                None => return false,
            };
            let raw_len = match if use_tls {
                tcp_https_get(dest_ip, port, host, path, out_slice)
            } else {
                tcp_http_get(dest_ip, port, host, path, out_slice)
            } {
                Some(l) => l,
                None => return false,
            };

            if let Some(body_start) = find_header_end(&out_slice[..raw_len]) {
                let headers = &out_slice[..body_start - 4];
                let status = parse_http_status(headers);
                if matches!(status, 301 | 302 | 303 | 307 | 308) {
                    if let Some(loc) = find_header_value(headers, b"Location") {
                        if loc.starts_with(b"http://") || loc.starts_with(b"https://") {
                            let lcopy = loc.len().min(255);
                            current_url[..lcopy].copy_from_slice(&loc[..lcopy]);
                            cur_len = lcopy;
                            continue;
                        } else if loc.starts_with(b"/") {
                            let scheme: &[u8] = if use_tls { b"https://" } else { b"http://" };
                            let mut next_url = [0u8; 256];
                            let mut np = 0usize;
                            for part in [scheme, host_port, loc] {
                                let take = part.len().min(255 - np);
                                next_url[np..np + take].copy_from_slice(&part[..take]);
                                np += take;
                            }
                            current_url = next_url;
                            cur_len = np;
                            continue;
                        }
                    }
                }
                let is_chunked = find_header_value(headers, b"Transfer-Encoding")
                    .map(|v| v.windows(7).any(|w| eq_ignore_ascii_case(w, b"chunked")))
                    .unwrap_or(false);
                let mut body_len = raw_len - body_start;
                out_slice.copy_within(body_start..raw_len, 0);
                if is_chunked {
                    body_len = decode_chunked_in_place(out_slice, body_len);
                }
                *out_length = body_len;
                return true;
            }
            *out_length = raw_len;
            return true;
        }
        false
    }
}
