/// @file plugin_feed.cpp
/// @brief A-1 MsduInfo feed:protobuf 编解码实现
#include "plugin_feed.h"

#include "plugin_wire.pb.h"

namespace bplc_ipc = ::bplc::plugin::ipc;

namespace plugin_feed {
namespace {

// ---- Qt 域对象 → proto ----
void fill_pairs_proto(const QVector<TeiMacPair>& in,
                      ::google::protobuf::RepeatedPtrField<bplc_ipc::TeiMacPair>* out) {
    out->Reserve(int(in.size()));
    for (const TeiMacPair& p : in) {
        bplc_ipc::TeiMacPair* q = out->Add();
        q->set_tei(p.tei);
        q->set_mac(p.mac);
    }
}

void fill_value_pairs_proto(const QVector<QPair<quint16, quint16>>& in,
                            ::google::protobuf::RepeatedPtrField<bplc_ipc::TeiValuePair>* out) {
    out->Reserve(int(in.size()));
    for (const auto& p : in) {
        bplc_ipc::TeiValuePair* q = out->Add();
        q->set_tei(p.first);
        q->set_value(p.second);
    }
}

template <typename T>
void fill_value_pairs_proto(const QVector<QPair<quint16, T>>& in,
                            ::google::protobuf::RepeatedPtrField<bplc_ipc::TeiValuePair>* out) {
    out->Reserve(int(in.size()));
    for (const auto& p : in) {
        bplc_ipc::TeiValuePair* q = out->Add();
        q->set_tei(p.first);
        q->set_value(int(p.second));
    }
}

void fill_topo_proto(const TopoEvent& e, bplc_ipc::TopoEvent* out) {
    out->set_kind(static_cast<bplc_ipc::TopoEventKind>(e.kind));
    out->set_nid(e.nid);
    out->set_cco_mac(e.cco_mac);
    fill_pairs_proto(e.nodes, out->mutable_nodes());
    fill_value_pairs_proto(e.routes, out->mutable_routes());
    fill_value_pairs_proto(e.up_routes, out->mutable_up_routes());
    out->set_discover_src_tei(e.discover_src_tei);
    for (quint16 t : e.neighbor_teis) out->add_neighbor_teis(t);
    out->set_neighbor_teis_present(e.neighbor_teis_present);
    for (quint64 m : e.leaves) out->add_leaves(m);
    out->mutable_comm_rates()->Reserve(int(e.comm_rates.size()));
    for (const CommRateInfo& c : e.comm_rates) {
        bplc_ipc::CommRateInfo* q = out->add_comm_rates();
        q->set_tei(c.tei);
        q->set_down(c.down);
        q->set_up(c.up);
    }
    out->set_is_rf(e.is_rf);
    out->set_is_rf_known(e.is_rf_known);
    fill_value_pairs_proto(e.rssi_entries, out->mutable_rssi_entries());
    fill_value_pairs_proto(e.neighbor_rates, out->mutable_neighbor_rates());
    fill_value_pairs_proto(e.neighbor_snrs, out->mutable_neighbor_snrs());
    out->set_proxy_tei(e.proxy_tei);
    out->set_proxy_up_rate(e.proxy_up_rate);
    out->set_proxy_down_rate(e.proxy_down_rate);
    out->set_min_link_rate(e.min_link_rate);
    out->set_rf_hop(e.rf_hop);
    out->set_rf_role(e.rf_role);
    out->set_link_type(e.link_type);
    out->set_module_type(e.module_type);
    fill_value_pairs_proto(e.node_link_types, out->mutable_node_link_types());
    out->set_proxy_comm_rate(e.proxy_comm_rate);
    out->set_proxy_down_comm_rate(e.proxy_down_comm_rate);
    out->set_min_comm_rate(e.min_comm_rate);
    for (quint16 t : e.child_teis) out->add_child_teis(t);
    out->set_restart_count(e.restart_count);
    out->set_sender_mac(e.sender_mac);
    out->set_desc(e.desc.toStdString());
    out->set_epoch_ms(e.epoch_ms);
    out->set_frame_index(e.frame_index);
}

void fill_msdu_proto(const MsduInfo& m, bplc_ipc::MsduInfo* out) {
    out->set_present(m.present);
    out->set_simple_head(m.simple_head);
    out->set_msdu_seq(m.msdu_seq);
    out->set_msdu_src_tei(m.msdu_src_tei);
    out->set_msdu_dst_tei(m.msdu_dst_tei);
    out->set_msdu_send_type(m.msdu_send_type);
    out->set_msdu_src_mac(m.msdu_src_mac);
    out->set_msdu_dst_mac(m.msdu_dst_mac);
    out->set_sta_mac(m.sta_mac);
    out->set_vlan_tag(m.vlan_tag);
    out->set_msdu_type(m.msdu_type);
    out->set_restart_count(m.restart_count);
    out->set_broadcast_direction(m.broadcast_direction);
    out->set_route_hops_left(m.route_hops_left);
    out->set_business_id(m.business_id);
    out->set_app_packet_type(m.app_packet_type);
    out->set_mme_type(m.mme_type);
    out->set_trans_direction_flag(m.trans_direction_flag);
    out->set_total_len(m.total_len);
    out->set_cascade(m.cascade);
    out->set_cascade_break_len(m.cascade_break_len);
    out->set_summary(m.summary.toStdString());
    // tree: excluded from the feed (user decision); slot 23 reserved.
    fill_pairs_proto(m.tei_mac_pairs, out->mutable_tei_mac_pairs());
    fill_pairs_proto(m.orig_srcs, out->mutable_orig_srcs());
    fill_pairs_proto(m.orig_dsts, out->mutable_orig_dsts());
    fill_topo_proto(m.topo_event, out->mutable_topo_event());
    out->mutable_topo_extra_events()->Reserve(int(m.topo_extra_events.size()));
    for (const TopoEvent& e : m.topo_extra_events)
        fill_topo_proto(e, out->add_topo_extra_events());
    // msdu_body: excluded from the feed (user decision); slot 29 reserved.
}

// ---- proto → Qt 域对象 ----
void fill_pairs_from_proto(const ::google::protobuf::RepeatedPtrField<bplc_ipc::TeiMacPair>& in,
                           QVector<TeiMacPair>* out) {
    out->reserve(int(in.size()));
    for (const bplc_ipc::TeiMacPair& q : in)
        out->append(TeiMacPair{quint16(q.tei()), q.mac()});
}

void fill_u16_pairs_from_proto(const ::google::protobuf::RepeatedPtrField<bplc_ipc::TeiValuePair>& in,
                               QVector<QPair<quint16, quint16>>* out) {
    out->reserve(int(in.size()));
    for (const bplc_ipc::TeiValuePair& q : in)
        out->append(QPair<quint16, quint16>(quint16(q.tei()), quint16(q.value())));
}

template <typename T>
void fill_value_pairs_from_proto(const ::google::protobuf::RepeatedPtrField<bplc_ipc::TeiValuePair>& in,
                                 QVector<QPair<quint16, T>>* out) {
    out->reserve(int(in.size()));
    for (const bplc_ipc::TeiValuePair& q : in)
        out->append(QPair<quint16, T>(quint16(q.tei()), T(q.value())));
}

void fill_topo_from_proto(const bplc_ipc::TopoEvent& in, TopoEvent* e) {
    e->kind = static_cast<TopoEventKind>(in.kind());
    e->nid = in.nid();
    e->cco_mac = in.cco_mac();
    fill_pairs_from_proto(in.nodes(), &e->nodes);
    fill_u16_pairs_from_proto(in.routes(), &e->routes);
    fill_u16_pairs_from_proto(in.up_routes(), &e->up_routes);
    e->discover_src_tei = quint16(in.discover_src_tei());
    e->neighbor_teis.clear();
    e->neighbor_teis.reserve(in.neighbor_teis_size());
    for (int i = 0; i < in.neighbor_teis_size(); ++i)
        e->neighbor_teis.append(quint16(in.neighbor_teis(i)));
    e->neighbor_teis_present = in.neighbor_teis_present();
    e->leaves.clear();
    e->leaves.reserve(in.leaves_size());
    for (int i = 0; i < in.leaves_size(); ++i) e->leaves.append(in.leaves(i));
    e->comm_rates.clear();
    e->comm_rates.reserve(in.comm_rates_size());
    for (const bplc_ipc::CommRateInfo& q : in.comm_rates())
        e->comm_rates.append(CommRateInfo{quint16(q.tei()), quint8(q.down()), quint8(q.up())});
    e->is_rf = in.is_rf();
    e->is_rf_known = in.is_rf_known();
    fill_value_pairs_from_proto(in.rssi_entries(), &e->rssi_entries);
    fill_value_pairs_from_proto(in.neighbor_rates(), &e->neighbor_rates);
    fill_value_pairs_from_proto(in.neighbor_snrs(), &e->neighbor_snrs);
    e->proxy_tei = quint16(in.proxy_tei());
    e->proxy_up_rate = qint16(in.proxy_up_rate());
    e->proxy_down_rate = qint16(in.proxy_down_rate());
    e->min_link_rate = qint16(in.min_link_rate());
    e->rf_hop = quint8(in.rf_hop());
    e->rf_role = quint8(in.rf_role());
    e->link_type = in.link_type();
    e->module_type = quint8(in.module_type());
    fill_value_pairs_from_proto(in.node_link_types(), &e->node_link_types);
    e->proxy_comm_rate = in.proxy_comm_rate();
    e->proxy_down_comm_rate = in.proxy_down_comm_rate();
    e->min_comm_rate = qint16(in.min_comm_rate());
    e->child_teis.clear();
    e->child_teis.reserve(in.child_teis_size());
    for (int i = 0; i < in.child_teis_size(); ++i)
        e->child_teis.append(quint16(in.child_teis(i)));
    e->restart_count = in.restart_count();
    e->sender_mac = in.sender_mac();
    e->desc = QString::fromUtf8(in.desc().data(), int(in.desc().size()));
    e->epoch_ms = in.epoch_ms();
    e->frame_index = in.frame_index();
}

void fill_msdu_from_proto(const bplc_ipc::MsduInfo& in, MsduInfo* m) {
    m->present = in.present();
    m->simple_head = in.simple_head();
    m->msdu_seq = quint16(in.msdu_seq());
    m->msdu_src_tei = in.msdu_src_tei();
    m->msdu_dst_tei = in.msdu_dst_tei();
    m->msdu_send_type = in.msdu_send_type();
    m->msdu_src_mac = in.msdu_src_mac();
    m->msdu_dst_mac = in.msdu_dst_mac();
    m->sta_mac = in.sta_mac();
    m->vlan_tag = in.vlan_tag();
    m->msdu_type = quint16(in.msdu_type());
    m->restart_count = quint8(in.restart_count());
    m->broadcast_direction = quint8(in.broadcast_direction());
    m->route_hops_left = quint8(in.route_hops_left());
    m->business_id = quint16(in.business_id());
    m->app_packet_type = quint8(in.app_packet_type());
    m->mme_type = quint16(in.mme_type());
    m->trans_direction_flag = quint8(in.trans_direction_flag());
    m->total_len = in.total_len();
    m->cascade = in.cascade();
    m->cascade_break_len = in.cascade_break_len();
    m->summary = QString::fromUtf8(in.summary().data(), int(in.summary().size()));
    // tree stays empty: never carried by the feed.
    m->tree.clear();
    fill_pairs_from_proto(in.tei_mac_pairs(), &m->tei_mac_pairs);
    fill_pairs_from_proto(in.orig_srcs(), &m->orig_srcs);
    fill_pairs_from_proto(in.orig_dsts(), &m->orig_dsts);
    fill_topo_from_proto(in.topo_event(), &m->topo_event);
    m->topo_extra_events.clear();
    m->topo_extra_events.reserve(in.topo_extra_events_size());
    for (const bplc_ipc::TopoEvent& q : in.topo_extra_events()) {
        TopoEvent e;
        fill_topo_from_proto(q, &e);
        m->topo_extra_events.append(std::move(e));
    }
}

} // namespace

QByteArray encode_msdu_feed(const ParseResult& r, const BplcFrame& frame) {
    Q_UNUSED(frame);
    bplc_ipc::MsduInfoFeed feed;
    bplc_ipc::FrameMeta* meta = feed.mutable_meta();
    meta->set_epoch_ms(r.meta.epoch_ms);
    meta->set_ntb_timestamp(r.meta.timestamp);
    meta->set_arrival_us(r.arrival_us);
    meta->set_net_id(r.mpdu.net_id);
    meta->set_channel(r.meta.channel);
    meta->set_is_rf(r.meta.is_rf);
    meta->set_protocol(entry_protocol_id(r.protocol));
    meta->set_accepted(r.accept);
    fill_msdu_proto(r.msdu, feed.mutable_msdu());
    std::string s;
    if (!feed.SerializeToString(&s)) return {};
    return QByteArray(s.data(), int(s.size()));
}

bool decode_msdu_feed(const QByteArray& payload, MsduInfo* msdu,
                      plugin_ipc::MsduFeedMeta* meta) {
    if (!msdu || !meta) return false;
    bplc_ipc::MsduInfoFeed feed;
    if (!feed.ParseFromArray(payload.constData(), int(payload.size()))) return false;
    const bplc_ipc::FrameMeta& fm = feed.meta();
    meta->epoch_ms = fm.epoch_ms();
    meta->ntb_timestamp = fm.ntb_timestamp();
    meta->arrival_us = fm.arrival_us();
    meta->net_id = fm.net_id();
    meta->channel = fm.channel();
    meta->is_rf = fm.is_rf();
    meta->protocol = fm.protocol();
    meta->accepted = fm.accepted();
    *msdu = MsduInfo();
    fill_msdu_from_proto(feed.msdu(), msdu);
    return true;
}

} // namespace plugin_feed
