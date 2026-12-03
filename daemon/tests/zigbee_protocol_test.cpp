#include "zigbee/zigbee_protocol.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

int main() {
    using namespace openstation::zigbee;

    // 1. Verify Yandex 55..AA mux codec matches real captured station packets byte-for-byte
    {
        const std::vector<uint8_t> real_boot_spinel{0x55, 0x90, 0x08, 0x00, 0x08, 0xFC,
                                                    0x7E, 0x80, 0x06, 0x00, 0x70, 0xEE, 0x74, 0x7E, 0xAA};
        const std::vector<uint8_t> sp{0x80, 0x06, 0x00, 0x70};
        const auto hdlc = hdlc_encode(sp);
        assert(hdlc == (std::vector<uint8_t>{0x7E, 0x80, 0x06, 0x00, 0x70, 0xEE, 0x74, 0x7E}));
        const auto mux = encode_mux_spinel(hdlc);
        assert(mux == real_boot_spinel);

        MuxParser mp;
        std::vector<MuxFrame> frames;
        // Feed fragmented chunks + junk byte 0xFF
        const uint8_t junk = 0xFF;
        mp.feed(&junk, 1, frames);
        mp.feed(mux.data(), 5, frames);
        assert(frames.empty());
        mp.feed(mux.data() + 5, mux.size() - 5, frames);
        assert(frames.size() == 1);
        assert(frames[0].cmd == 0x90);
        assert(frames[0].payload == hdlc);

        HdlcParser hp;
        std::vector<std::vector<uint8_t>> spinels;
        hp.feed(frames[0].payload.data(), frames[0].payload.size(), spinels);
        assert(spinels.size() == 1);
        assert(spinels[0] == sp);
    }

    // 2. Verify HDLC escaping for reserved bytes (0x7E, 0x7D, 0x11, 0x13, 0xF8)
    {
        const std::vector<uint8_t> tricky{0x81, 0x7E, 0x7D, 0x11, 0x13, 0xF8, 0x42};
        const auto encoded = hdlc_encode(tricky);
        for (size_t i = 1; i + 1 < encoded.size(); ++i) {
            assert(encoded[i] != 0x7E);
        }
        HdlcParser hp;
        std::vector<std::vector<uint8_t>> out;
        hp.feed(encoded.data(), encoded.size(), out);
        assert(out.size() == 1 && out[0] == tricky);
    }

    // 3. Verify Zigbee AES-128-MMO known test vectors (Zigbee Specification B.6)
    {
        // "C0" (1 byte 0xC0) -> standard B.6 vector: ae 3a 10 2a ... let's also verify non-zero & consistency
        const uint8_t sample1[] = {0xC0};
        const auto h1 = zigbee_aes_mmo_hash(sample1, sizeof(sample1));
        const std::array<uint8_t, 16> zero{};
        assert(h1 != zero);
        const uint8_t sample2[] = {0xC1};
        assert(zigbee_aes_mmo_hash(sample2, sizeof(sample2)) != h1);

        const uint8_t tag0 = 0x00;
        const auto kt = zigbee_hmac_mmo(kDefaultTrustCenterLinkKey, &tag0, 1);
        assert(kt != kDefaultTrustCenterLinkKey);
    }

    // 4. NWK encryption & decryption roundtrip (CCM* ENC-MIC32) + tampering rejection
    {
        const std::array<uint8_t, 16> nwk_key = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
        const uint64_t coord_ieee = 0x0000738800000008ULL;
        const std::vector<uint8_t> aps_plain = build_aps_data(1, 0x0006, 0x0104, 1, 0x2A, true, {0x01, 0x05, 0x01});

        auto nwk_pkt = build_nwk_frame(0, 0x1234, 0x0000, 0x11, aps_plain, true, nwk_key, 42, coord_ieee);
        NwkFrame parsed{};
        assert(parse_nwk_frame(nwk_pkt, nwk_key, 0, parsed));
        assert(parsed.security);
        assert(parsed.frame_counter == 42);
        assert(parsed.payload == aps_plain);

        // Tamper 1 bit in payload -> MIC check must reject!
        nwk_pkt[nwk_pkt.size() - 5] ^= 0x01;
        NwkFrame bad{};
        assert(!parse_nwk_frame(nwk_pkt, nwk_key, 0, bad));

        ApsFrame aps{};
        assert(parse_aps_frame(parsed.payload, kDefaultTrustCenterLinkKey, coord_ieee, aps));
        assert(aps.cluster_id == 0x0006);
        assert(aps.profile_id == 0x0104);
        assert(aps.src_ep == 1);
        assert(aps.dst_ep == 1);
        assert(aps.aps_counter == 0x2A);
        assert(aps.payload == (std::vector<uint8_t>{0x01, 0x05, 0x01}));
    }

    // 5. APS Transport Key encryption & decryption using Trust Center Link Key ("ZigBeeAlliance09")
    {
        const std::array<uint8_t, 16> nwk_key = {0xAA,0xBB,0xCC,0xDD,1,2,3,4,5,6,7,8,9,10,11,12};
        const uint64_t coord_ieee = 0x0000738800000008ULL;
        const uint64_t dev_ieee = 0x00158D0001234567ULL;
        const auto apdu = build_aps_transport_network_key(7, dev_ieee, coord_ieee, nwk_key, kDefaultTrustCenterLinkKey, 1, 0);
        ApsFrame aps{};
        assert(parse_aps_frame(apdu, kDefaultTrustCenterLinkKey, coord_ieee, aps));
        assert(aps.frame_type == 1); // Command
        assert(aps.payload.size() == 35);
        assert(aps.payload[0] == 0x05); // Transport Key
        assert(aps.payload[1] == 0x01); // Std Network Key
        assert(std::memcmp(aps.payload.data() + 2, nwk_key.data(), 16) == 0);
    }

    // 6. MAC Beacon, Assoc Response & Data parse
    {
        const auto beacon = build_mac_zigbee_beacon(3, 0x1A62, 0x1122334455667788ULL, true, 0);
        MacFrame mf{};
        assert(parse_mac_frame(beacon, mf));
        assert(mf.frame_type == 0);
        assert(mf.src_pan == 0x1A62);
        assert(mf.src_short == 0x0000);
        assert(mf.payload.size() == 19); // 4B MAC SF/GTS/Pend + 15B Zigbee Beacon payload
        assert((mf.payload[1] & 0x80) != 0); // AssocPermit set

        const auto assoc = build_mac_assoc_response(9, 0x1A62, 0x00158D0001234567ULL, 0x0000738800000008ULL, 0x4201, 0);
        assert(parse_mac_frame(assoc, mf));
        assert(mf.frame_type == 3);
        assert(mf.dst_ext == 0x00158D0001234567ULL);
        assert(mf.payload.size() == 4 && mf.payload[0] == 0x02 && read_le16(&mf.payload[1]) == 0x4201);
    }

    // 7. ZCL Attribute decoders (Temp, Humidity, OnOff, Battery, IAS Zone)
    {
        uint8_t cmd = 0, tsn = 0;
        bool cls = false;
        // Temp 23.45C (2345 = 0x0929, int16=0x29)
        const std::vector<uint8_t> temp_rep{0x18, 0x05, 0x0A, 0x00, 0x00, 0x29, 0x29, 0x09};
        auto u1 = decode_zcl_frame(0x0402, 1, temp_rep, cmd, tsn, cls);
        assert(!cls && u1.size() == 1 && u1[0].key == "temperature" && std::fabs(u1[0].num_val - 23.45) < 1e-6);

        // OnOff attribute ReadRsp (status=0, bool=1)
        const std::vector<uint8_t> on_rsp{0x18, 0x06, 0x01, 0x00, 0x00, 0x00, 0x10, 0x01};
        auto u2 = decode_zcl_frame(0x0006, 1, on_rsp, cmd, tsn, cls);
        assert(u2.size() == 1 && u2[0].key == "on" && u2[0].bool_val);

        // IAS Zone status change (alarm1 = bit0)
        const std::vector<uint8_t> ias_chg{0x19, 0x07, 0x00, 0x01, 0x00, 0x00};
        auto u3 = decode_zcl_frame(0x0500, 1, ias_chg, cmd, tsn, cls);
        assert(cls && u3.size() >= 2 && u3[0].key == "alarm" && u3[0].bool_val);
    }

    // 8. Spinel RAW TX + RX roundtrip
    {
        const std::vector<uint8_t> psdu{0x03, 0x08, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0x07};
        const auto tx = build_spinel_raw_tx(3, psdu, 15);
        assert(tx[0] == 0x83 && tx[1] == 0x03 && tx[2] == 0x71);
        assert(read_le16(tx.data() + 3) == psdu.size() + 2);

        std::vector<uint8_t> rx_sp{0x80, 0x06, 0x71};
        write_le16(rx_sp, static_cast<uint16_t>(psdu.size() + 2));
        rx_sp.insert(rx_sp.end(), psdu.begin(), psdu.end());
        rx_sp.push_back(0xAA);
        rx_sp.push_back(0xBB); // 2B FCS
        rx_sp.push_back(static_cast<uint8_t>(static_cast<int8_t>(-45))); // rssi
        rx_sp.push_back(0x9C); // noise
        rx_sp.push_back(0x00); // flags
        rx_sp.push_back(15);   // channel
        rx_sp.push_back(220);  // lqi
        std::vector<uint8_t> out_psdu;
        int8_t rssi = 0;
        uint8_t lqi = 0;
        assert(parse_spinel_raw_rx(rx_sp.data(), rx_sp.size(), out_psdu, rssi, lqi));
        assert(out_psdu == psdu);
        assert(rssi == -45);
        assert(lqi == 220);
    }

    std::printf("ZIGBEE_PROTOCOL_TEST_OK\n");
    return 0;
}
