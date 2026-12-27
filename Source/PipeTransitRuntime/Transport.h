#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

// The game owns all volumes. The ring only records how much of each pipe's
// volume is still travelling. Rebuilding never adds those loads to the save.
namespace Transit
{
constexpr double Step = 0.05;
constexpr float Dry = -1.e8f;
enum class Kind { Source, Sink, Pipe, Junction, Tank, Gate };

struct Box
{
    Kind kind;
    double capacity, rate, stock = 0, incoming = 0, outgoing = 0;
    std::vector<int> ports;
    std::vector<double> belt;
    // Metres in world space. A positive lift on a Gate distinguishes a pump
    // from a check valve. No pressure or acceleration enters the load rate.
    double meters = 0;
    float z = 0, lift = 0, height = 0, head = 0, lowPort = 0, highPort = 0, peak = 0;
    // Preserve the ceiling for a batch when its intermittent source goes
    // quiet in transit. A live upstream level always supersedes this value.
    float carried = Dry;
    // Physical socket heights still exist when a pipe has a loose end.
    // Use both sockets for the last segment, even on a production branch.
    bool hasPhysicalPipeEnds = false;
    float physicalLow = 0, physicalHigh = 0;
    float Ceiling() const { return std::max(lowPort,head == Dry ? carried : head); }
    bool powered = true;
    int wet = 0;
    bool processWater = false;
    int slot = 0;
    double travelling = 0;
    Box(Kind k, double volume, double speed, double length) :
        kind(k), capacity(volume), rate(speed), meters(length)
    {
        ResizeBelt();
    }
    void ResizeBelt()
    {
        if (kind == Kind::Pipe)
        {
            // 10 m/s. Leave room for a new load even on short sections.
            int steps = int(std::round(meters / (10 * Step)));
            int room = int(capacity / (std::max(0.01, rate) * Step)) - 1;
            int count = std::max(1, std::min(steps, room));
            if (count != int(belt.size()))
            {
                // As on reload, the native stock is retained exactly once.
                belt.assign(count,0.);
                travelling = 0;
                slot = 0;
            }
        }
    }
    bool Pump() const { return kind == Kind::Gate && lift>0; }
    float Surface() const { return z + height * float(std::min(1.,stock/capacity)); }
    double Ready() const { return std::max(0., stock - travelling); }
    double Free() const { return std::max(0., capacity - stock); }
    void Read(double amount)
    {
        stock = std::max(0., amount);
        if (stock == 0) carried = Dry;
        if (stock + 0.0001 < travelling || (stock == 0 && travelling > 0))
        {
            std::fill(belt.begin(), belt.end(), 0.);
            travelling = 0;
        }
    }
    void Begin()
    {
        incoming = outgoing = 0;
        if (!belt.empty())
        {
            travelling = std::max(0., travelling - belt[slot]);
            belt[slot] = 0;
        }
    }
    void Finish()
    {
        stock = std::max(0., stock - outgoing + incoming);
        if (stock == 0) carried = Dry;
        if (!belt.empty())
        {
            belt[slot] = incoming;
            travelling += incoming;
            slot = (slot + 1) % int(belt.size());
        }
    }
};

struct Link
{
    int end[2];
    bool allowed[2];
    int direction = -1;
    double load = 0;
    double demand = 1;
    double net = 0;
    int priority = 0;
    float z = 0;
    bool spare = false;
    double SignedLoad() const { return direction == 0 ? load : -load; }
};

class Network
{
    // Ports are numbered 2*i and 2*i+1 for the two ends of link i.
    int Owner(int p) const { return links[p/2].end[p%2]; }
    bool Allows(int p) const { return links[p/2].allowed[p%2]; }
    struct Run
    {
        std::vector<int> path;
        int a, b, dir = -1;
        bool cross = false;
        int reverseTicks = 0;
        int sideTank = -1;
    };
    std::vector<Run> runs;
    bool routesChanged = false;
    bool liftDirty = true;
    // Only otherwise unused links may fill. Anchors are the boundaries
    // with production runs. A free branch can never send back into one.
    struct Root { int id, hold; };
    std::vector<Root> roots;
    std::vector<int> spareLinks, distance, queueFill;
    bool fillDirty = false;

    void FindSpareLinks()
    {
        roots.clear();
        spareLinks.clear();
        // Reserve dynamically balanced runs even while their direction is idle.
        for (Link& e : links) e.spare = e.direction < 0;
        for (const Run& r : runs)
            for (int p : r.path) links[p/2].spare = false;
        for (int i=0; i<int(links.size()); ++i)
            if (links[i].spare) spareLinks.push_back(i);
        if (spareLinks.empty()) return;
        for (int i=0; i<int(boxes.size()); ++i)
        {
            const Box& n=boxes[i];
            bool main=false, branch=false;
            for (int p : n.ports)
            {
                if (links[p/2].spare) branch=true;
                else main=true;
            }
            if (!branch || n.kind==Kind::Sink) continue;
            if (main) roots.push_back({i,-1});
            else if (n.kind==Kind::Source) roots.push_back({i,0});
        }
        fillDirty=true;
    }

    void UpdatePrefillDirections()
    {
        bool live=false;
        for (Root& r : roots)
        {
            if (r.hold>=0)
            {
                // Keep intermittent extractors across the gap between batches.
                int old=r.hold;
                r.hold=boxes[r.id].stock>0.00001 ? 50 : std::max(0,old-1);
                fillDirty |= (!old != !r.hold);
            }
            live |= r.hold!=0;
        }
        if (!live || !fillDirty) return;
        fillDirty=false;
        distance.assign(boxes.size(),-1);
        queueFill.clear();
        for (const Root& r : roots)
            if (r.hold)
            {
                queueFill.push_back(r.id);
                distance[r.id]=0;
            }
        // Orient a ring away from all active feeds. Equal-depth neighbours
        // already have their own inlet and need no circulating flow.
        for (size_t k=0; k<queueFill.size(); ++k)
        {
            int from=queueFill[k];
            const Box& n=boxes[from];
            if (n.rate<=0) continue;
            for (int p : n.ports)
            {
                int next=Owner(p^1);
                const Link& e=links[p/2];
                if (!e.spare || !Allows(p) || distance[next]>=0) continue;
                if (liquid && e.z>n.Ceiling()+Tolerance) continue;
                distance[next]=distance[from]+1;
                queueFill.push_back(next);
            }
        }
        for (int i : spareLinks)
        {
            Link& e=links[i];
            int a=distance[e.end[0]], b=distance[e.end[1]];
            e.direction=-1;
            if (a<0 || b<0) continue;
            if (a<b && e.allowed[0]) e.direction=0;
            if (b<a && e.allowed[1]) e.direction=1;
        }
    }
    std::vector<int> headQueue;
    static constexpr float Tolerance = .01f;
    int levelTimer = 0;

    void UpdateLift()
    {
        // A quiet tick between two batches must not de-prime a working pump.
        // A loss of electrical power, on the other hand, takes effect now.
        const bool sampleTanks = (--levelTimer <= 0);
        if (sampleTanks) levelTimer = 5;
        for (Box& n : boxes)
        {
            if (n.kind == Kind::Tank)
            {
                if (sampleTanks || (n.stock>0)!=(n.wet>0)) liftDirty = true;
                n.wet = n.stock>0 ? 1 : 0;
            }
            if (n.kind!=Kind::Source && !n.Pump()) continue;
            int old=n.wet;
            n.wet=n.stock>0.00001 ? 20 : std::max(0,old-1);
            if ((old>0)!=(n.wet>0)) liftDirty=true;
        }
        if (!liftDirty) return;
        liftDirty=false;
        fillDirty=true;
        headQueue.clear();
        for (int i=0; i<int(boxes.size()); ++i)
        {
            Box& n=boxes[i];
            n.head=Dry;
            if (n.kind==Kind::Source && n.wet) n.head=n.z+n.lift;
            // Only a batch that has physically entered a pump can prime it.
            if (n.Pump() && n.wet) n.head=n.z+(n.powered ? n.lift : 0.f);
            if (n.kind==Kind::Tank && n.wet) n.head=n.Surface();
            if (n.head>Dry) headQueue.push_back(i);
        }
        // Carry the best absolute level through physically connected ports.
        // Ordinary pipes can share head either way; valves and pumps cannot.
        // A pump only resets head on reaching its inlet, never adds to it.
        for (size_t k=0; k<headQueue.size(); ++k)
        {
            const Box& a=boxes[headQueue[k]];
            for (int p:a.ports)
            {
                if (!Allows(p) || links[p/2].z>a.head+Tolerance) continue;
                int j=Owner(p^1);
                Box& b=boxes[j];
                float next=a.head;
                if (b.Pump()) continue;
                if (b.kind==Kind::Tank && b.stock<b.capacity-.001) continue;
                if (next>b.head)
                {
                    b.head=next;
                    headQueue.push_back(j);
                }
            }
        }
    }

    double Space(const Box& a, const Box& b, const Link& e) const
    {
        if (!liquid) return b.Free();
        // With no upstream pressure, residual stock still drains on the level
        // or downhill. Never allow a partly filled riser to feed its top.
        const float highest = a.Ceiling();
        if (e.z > highest+Tolerance) return 0;
        if (b.kind==Kind::Pipe && b.highPort>highest+Tolerance && b.highPort>b.lowPort)
            return std::max(0., b.capacity*(highest-b.lowPort)/(b.highPort-b.lowPort)-b.stock);
        if (b.kind==Kind::Tank && b.height>0 && highest<b.z+b.height)
            return std::max(0.,b.capacity*(highest-b.z)/b.height-b.stock);
        return b.Free();
    }
    bool Terminal(int i) const
    {
        const Box& n = boxes[i];
        return n.ports.size() != 2 || n.kind == Kind::Tank ||
               n.kind == Kind::Source || n.kind == Kind::Sink;
    }
    // Flood outward from machines, then use tanks for ports with no machine.
    // Do not turn around on the same link: a short branch must not starve a
    // longer one just because its destination is closer.
    static constexpr int None = 1000000000;
    static constexpr int Storage = None / 2;
    std::vector<int> Routes(bool supply) const
    {
        std::vector<int> dist(links.size()*2, None), queue;
        auto visit = [&](int p, int cost)
        {
            if (Allows(supply ? p : p^1) && dist[p] == None)
            {
                dist[p] = cost;
                queue.push_back(p);
            }
        };
        for (int pass = 0; pass < 2; ++pass)
        {
            Kind target = pass ? Kind::Tank : (supply ? Kind::Source : Kind::Sink);
            queue.clear();
            for (const Box& n : boxes)
                if (n.kind == target)
                    for (int p : n.ports) visit(p, pass ? Storage : 0);
            for (size_t k = 0; k < queue.size(); ++k)
            {
                int p = queue[k];
                for (int q : boxes[Owner(p^1)].ports)
                    if (q != (p^1)) visit(q, dist[p]+1);
            }
        }
        return dist;
    }
    void Direct(Run& r, int d)
    {
        if (r.dir == d) return;
        r.dir = d;
        routesChanged = true;
        for (int p : r.path)
            links[p/2].direction = d < 0 ? -1 : ((p%2)^d);
    }

    void Balance(Run& r)
    {
        const Box& a = boxes[r.a];
        const Box& b = boxes[r.b];
        if (r.sideTank >= 0)
        {
            int j = r.sideTank ^ 1;
            const Box& hub = j == 0 ? a : b;
            // Only excess enters a side tank. A single direction applies to
            // the whole spur, including the pipes between tank and junction.
            if (hub.stock > hub.capacity * .65) Direct(r, j);
            if (hub.stock < hub.capacity * .25) Direct(r, j^1);
        }
        else if (r.cross)
        {
            // A normal batch entering a small hub must not reverse the line.
            const Box& from = r.dir == 0 ? a : b;
            const Box& to = r.dir == 0 ? b : a;
            if (to.stock > to.capacity*(r.reverseTicks ? .40 : .51) &&
                from.stock < from.capacity*(r.reverseTicks ? .3 : .15))
            {
                if (++r.reverseTicks >= 100)
                {
                    Direct(r, r.dir^1);
                    r.reverseTicks = 0;
                }
            }
            else r.reverseTicks = 0;
        }
    }

    // For a tree, count the consumers on each branch minus the portion
    // covered by its own producers. This also orients shared trunk sections.
    // Rings use the generic path search below.
    void Branches()
    {
        const int count = int(boxes.size());
        if (!count || int(links.size()) != count-1) return;
        double sources = 0;
        int sinks = 0;
        auto feed = [&](const Box& b){
            return b.ports.empty() ? b.rate : std::min(b.rate,boxes[Owner(b.ports[0]^1)].rate);
        };
        for (const auto& n : boxes)
        {
            if (n.kind == Kind::Source) sources += feed(n);
            sinks += n.kind == Kind::Sink;
        }
        if (!sources || !sinks) return;
        std::vector<int> order{0},parent(count,-1);
        for (size_t k=0; k<order.size(); ++k)
            for (int p : boxes[order[k]].ports)
            {
                int j = Owner(p^1);
                if (j && parent[j] < 0) {parent[j]=p;order.push_back(j);}
            }
        if (int(order.size()) != count) return;
        std::vector<double> net(count);
        for (int k=count-1; k>0; --k)
        {
            const int j=order[k], p=parent[j];
            if (boxes[j].kind == Kind::Sink) net[j] += 1;
            if (boxes[j].kind == Kind::Source) net[j] -= sinks*feed(boxes[j])/sources;
            net[Owner(p)] += net[j];
            links[p/2].net = (p%2) ? -net[j] : net[j];
        }
    }

    // Only on a topology/direction change. Forward: identify return branches.
    // Backward: a branch with ten machines gets ten shares, not one. Divide
    // at merges so parallel feeders do not count the same users twice.
    void Plan()
    {
        routesChanged = false;
        int count = int(boxes.size());
        std::vector<int> degree(count), order, origins(count);
        std::vector<double> need(count);
        for (Link& e : links)
        {
            e.demand = 1;
            e.priority = 0;
            if (!e.spare && e.direction >= 0) ++degree[e.end[e.direction^1]];
        }
        auto left = degree;
        for (int i=0; i<count; ++i)
        {
            boxes[i].peak=boxes[i].z;
            if (!left[i]) order.push_back(i);
            if (boxes[i].kind == Kind::Source) origins[i] = boxes[i].processWater ? 2 : 1;
            if (boxes[i].kind == Kind::Sink) need[i] = 1;
        }
        for (size_t k=0; k<order.size(); ++k)
        {
            int i = order[k];
            for (int p : boxes[i].ports)
            {
                Link& e = links[p/2];
                if (e.spare || e.direction != p%2) continue;
                int j = Owner(p^1);
                origins[j] |= origins[i];
                // Dedicated process return > mixed feed > make-up water.
                e.priority = origins[i] == 2 ? 2 : (origins[i] == 3 ? 1 : 0);
                if (!--left[j]) order.push_back(j);
            }
        }
        for (auto k=order.rbegin(); k!=order.rend(); ++k)
        {
            int i = *k;
            if (!degree[i]) continue;
            const double part = need[i] > 0 ? need[i]/degree[i] : 1.;
            for (int p : boxes[i].ports)
            {
                Link& e = links[p/2];
                if (e.spare || e.direction != ((p%2)^1)) continue;
                double branch = e.direction==0 ? e.net : -e.net;
                e.demand = branch>.001 ? branch : part;
                need[Owner(p^1)] += part;
                Box& prev=boxes[Owner(p^1)];
                prev.peak=std::max(prev.peak,boxes[i].Pump() ? e.z : std::max(e.z,boxes[i].peak));
            }
        }
    }

    // Distribute one batch among ready ports. A blocked or slow port gives
    // its unused share back immediately. Only real branches need arbitration.
    void Share(const Box& n, bool sending, double budget)
    {
        auto eligible = [sending](const Link& e,int p)
        {
            return e.direction >= 0 && (e.direction == p%2) == sending;
        };
        // A loose branch may take only what the production ports leave.
        auto priority = [sending](const Link& e) {
            return sending ? (e.spare ? -1 : 0) : e.priority;
        };
        int top = -10, bottom = 10;
        double total = 0;
        for (int p : n.ports)
        {
            const Link& e = links[p/2];
            if (!eligible(e,p)) continue;
            int rank = priority(e);
            top = std::max(top,rank);
            bottom = std::min(bottom,rank);
            total += e.load;
        }
        if (total == 0 || (top == bottom && total <= budget)) return;
        for (int rank = top; rank>=bottom; --rank)
        {
            // Stop make-up water from packing the shared junction while
            // the consumer is stopped. Return water may use the rest.
            if (!sending && rank == top-1 && n.kind == Kind::Junction)
                budget = std::max(0., budget - n.capacity*.75);
            double weight = 0, sum = 0;
            auto member = [&](const Link& e,int p) {
                return eligible(e,p) && rank==priority(e) && e.load>0;
            };
            for (int p : n.ports)
            {
                const Link& e = links[p/2];
                if (member(e,p)) { weight += sending ? e.demand : 1.; sum += e.load; }
            }
            if (sum <= budget) { budget -= sum; continue; }
            double prev = 0;
            while (weight > 0)
            {
                double share = std::max(0.,budget/weight);
                bool done = true;
                for (int p : n.ports)
                {
                    const Link& e = links[p/2];
                    if (!member(e,p)) continue;
                    double w = sending ? e.demand : 1.;
                    if (e.load > prev*w && e.load <= share*w)
                    {
                        weight -= w;
                        budget -= e.load;
                        done = false;
                    }
                }
                if (done)
                {
                    for (int p : n.ports)
                    {
                        Link& e = links[p/2];
                        if (member(e,p)) e.load = std::min(e.load,share*(sending ? e.demand : 1.));
                    }
                    break;
                }
                prev = share;
            }
            budget = 0;
        }
    }

public:
    bool liquid = false;
    void SetPower(int id, bool on)
    {
        if (boxes[id].powered != on) liftDirty=true;
        boxes[id].powered=on;
    }
    std::vector<Box> boxes;
    std::vector<Link> links;
    int Add(Kind kind, double cap = 10, double rate = 10, double meters = 0)
    {
        boxes.emplace_back(kind, cap, rate, meters);
        return int(boxes.size()) - 1;
    }
    void Connect(int a, int b, bool forward = true, bool reverse = true, float elevation = 0)
    {
        int p = int(links.size()) * 2;
        boxes[a].ports.push_back(p);
        boxes[b].ports.push_back(p+1);
        links.push_back({{a,b}, {forward && boxes[a].kind != Kind::Sink && boxes[b].kind != Kind::Source,
                                  reverse && boxes[b].kind != Kind::Sink && boxes[a].kind != Kind::Source}});
        links.back().z=elevation;
    }

    void Build()
    {
        runs.clear();
        routesChanged = true;
        liftDirty = true;
        bool source=false, destination=false;
        for (const Box& n : boxes)
        {
            source |= n.kind==Kind::Source;
            destination |= n.kind==Kind::Sink || n.kind==Kind::Tank;
        }
        roots.clear();
        spareLinks.clear();
        for (Box& n:boxes)
        {
            n.lowPort=n.highPort=n.ports.empty()?n.z:links[n.ports.front()/2].z;
            for (int p:n.ports)
            {
                n.lowPort=std::min(n.lowPort,links[p/2].z);
                n.highPort=std::max(n.highPort,links[p/2].z);
            }
            if (liquid && n.kind == Kind::Pipe && n.ports.size() == 1 && n.hasPhysicalPipeEnds)
            {
                n.lowPort = std::min(n.lowPort, n.physicalLow);
                n.highPort = std::max(n.highPort, n.physicalHigh);
            }
        }
        for (Link& e : links) { e.direction = -1; e.net=0; e.spare=false; }
        if (!destination)
        {
            if (source) FindSpareLinks();
            return;
        }
        Branches();
        auto src = Routes(true);
        auto dst = Routes(false);
        std::vector<bool> seen(links.size());
        for (int i = 0; i < int(boxes.size()); ++i)
        {
            if (!Terminal(i)) continue;
            for (int start : boxes[i].ports)
            {
                if (seen[start/2]) continue;
                Run r;
                int p = start;
                bool ab = true, ba = true;
                r.a = i;
                for (;;)
                {
                    seen[p/2] = true;
                    r.path.push_back(p);
                    ab &= Allows(p);
                    ba &= Allows(p^1);
                    r.b = Owner(p^1);
                    if (Terminal(r.b)) break;
                    const auto& next = boxes[r.b].ports;
                    p = (next[0] == (p^1)) ? next[1] : next[0];
                }
                if (r.a == r.b) continue;
                const int sa = src[start], sb = src[p^1], da = dst[start], db = dst[p^1];
                const bool toB = ab && sa < None && db < None;
                const bool toA = ba && sb < None && da < None;
                if (toA && toB)
                {
                    if (boxes[r.a].kind == Kind::Tank && sb < Storage && db < Storage && sa >= Storage && da >= Storage)
                        r.sideTank = 0;
                    if (boxes[r.b].kind == Kind::Tank && sa < Storage && da < Storage && sb >= Storage && db >= Storage)
                        r.sideTank = 1;
                    r.cross = sa < Storage && sb < Storage && da < Storage && db < Storage;
                    double balance = links[start/2].net * (start%2 ? -1 : 1);
                    if (r.cross && std::abs(balance)>.001)
                        Direct(r, balance > 0 ? 0 : 1);
                    else if (r.sideTank < 0 && std::min(sa,sb) < Storage)
                        Direct(r, sa + db <= sb + da ? 0 : 1);
                    else if (r.sideTank < 0 && std::min(da,db) < Storage)
                        Direct(r, db <= da ? 0 : 1);
                }
                else if (toB || toA) Direct(r, toB ? 0 : 1);
                // Existing stock can still drain after the source was removed.
                else if (ab && db < Storage && da >= Storage) Direct(r, 0);
                else if (ba && da < Storage && db >= Storage) Direct(r, 1);
                if (r.sideTank >= 0 || r.cross) runs.push_back(std::move(r));
            }
        }
        if (source) FindSpareLinks();
    }

    void RateChanged(int id, double value)
    {
        if ((boxes[id].rate<=0)!=(value<=0)) fillDirty=true;
        boxes[id].rate=value;
    }

    void Tick()
    {
        for (Box& n : boxes) n.Begin();
        for (Run& r : runs) Balance(r);
        if (routesChanged) Plan();
        if (liquid) UpdateLift();
        if (!roots.empty()) UpdatePrefillDirections();
        for (Link& e : links)
        {
            e.load = 0;
            if (e.direction < 0) continue;
            const Box& a = boxes[e.end[e.direction]];
            const Box& b = boxes[e.end[e.direction^1]];
            e.load = std::min({a.Ready(), Space(a,b,e), Step * std::min(a.rate,b.rate)});
        }
        for (const Run& r : runs)
        {
            if (r.cross && r.dir >= 0)
            {
                const Box& to = boxes[r.dir==0 ? r.b : r.a];
                Link& end = links[(r.dir==0 ? r.path.back() : r.path.front())/2];
                if (to.kind == Kind::Junction)
                    end.load = std::min(end.load,std::max(0.,.55*to.capacity-to.stock));
                Link& start = links[(r.dir==0 ? r.path.front() : r.path.back())/2];
                if (std::abs(start.net)<.001)
                {
                    const Box& from = boxes[r.dir==0 ? r.a : r.b];
                    start.load = std::min(start.load,std::max(0.,from.stock - from.capacity*.35));
                }
            }
            if (r.reverseTicks)
            {
                // Check for a real supply reversal with the bridge isolated:
                // otherwise a delivery alone could trigger its own return.
                links[r.path.front()/2].load = links[r.path.back()/2].load = 0;
            }
            if (r.sideTank < 0 || r.dir < 0) continue;
            const Box& hub = boxes[r.sideTank == 0 ? r.b : r.a];
            Link& tap = links[(r.sideTank == 0 ? r.path.back() : r.path.front())/2];
            double extra = hub.stock - .45 * hub.capacity;
            tap.load = std::min(tap.load, std::max(0., r.dir == r.sideTank ? -extra : extra));
        }
        for (const Box& n : boxes)
            if (n.ports.size() > 1) Share(n, true, n.Ready());
        for (const Box& n : boxes)
            if (n.ports.size() > 1) Share(n, false, n.Free());
        for (const Link& e : links)
        {
            if (e.load <= 0) continue;
            Box& a=boxes[e.end[e.direction]];
            Box& b=boxes[e.end[e.direction^1]];
            a.outgoing += e.load;
            if (liquid && b.kind != Kind::Tank && !b.Pump())
                b.carried = b.incoming > 0 ? std::max(b.carried,a.Ceiling()) : a.Ceiling();
            b.incoming += e.load;
        }
        for (Box& n : boxes) n.Finish();
    }
};
}



