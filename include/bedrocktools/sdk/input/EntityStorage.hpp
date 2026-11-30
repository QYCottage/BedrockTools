#pragma once

#include <bedrocktools/sdk/Memory.hpp>
#include <bedrocktools/sdk/offsets/Entity.hpp>

namespace bedrocktools::sdk {

class EntityStorageView {
public:
    explicit EntityStorageView(void* context) : context(context) {}

    template <class Component>
    Component* component(std::uint32_t id) const {
        const auto* storage = findStorage(id);
        if (!storage) return nullptr;

        const auto entity = field<std::uint32_t>(context, offsets::EntityContext::mEntity);
        const auto entityIndex = entity & offsets::EntityStorage::IndexMask;
        const auto* sparse = page<std::uint32_t>(storage, offsets::EntityStorage::mSparseBegin,
            offsets::EntityStorage::mSparseEnd, entityIndex / offsets::EntityStorage::SparsePageSize);
        if (!sparse) return nullptr;

        const auto packed = sparse[entityIndex % offsets::EntityStorage::SparsePageSize];
        if ((packed ^ (entity & offsets::EntityStorage::GenerationMask)) >= offsets::EntityStorage::IndexMask)
            return nullptr;
        const auto packedIndex = packed & offsets::EntityStorage::IndexMask;
        auto* payload = page<Component>(storage, offsets::EntityStorage::mPayloadBegin,
            offsets::EntityStorage::mPayloadEnd, packedIndex / offsets::EntityStorage::PackedPageSize);
        return payload ? payload + packedIndex % offsets::EntityStorage::PackedPageSize : nullptr;
    }

private:
    struct Node {
        std::size_t next;
        std::uint32_t id;
        std::uint32_t padding;
        void* storage;
        std::uintptr_t owner;
    };

    static_assert(sizeof(Node) == offsets::EntityRegistryNode::Size);
    static_assert(offsetof(Node, next) == offsets::EntityRegistryNode::mNext);
    static_assert(offsetof(Node, id) == offsets::EntityRegistryNode::mComponentId);
    static_assert(offsetof(Node, storage) == offsets::EntityRegistryNode::mStorage);

    const void* findStorage(std::uint32_t id) const {
        if (!context) return nullptr;
        const auto* registry = field<const void*>(context, offsets::EntityContext::mRegistry);
        if (!registry) return nullptr;

        const auto buckets = field<const std::size_t*>(registry, offsets::EntityRegistry::mBucketsBegin);
        const auto bucketsEnd = field<const std::size_t*>(registry, offsets::EntityRegistry::mBucketsEnd);
        const auto* nodes = field<const Node*>(registry, offsets::EntityRegistry::mNodesBegin);
        const auto* nodesEnd = field<const Node*>(registry, offsets::EntityRegistry::mNodesEnd);
        if (!buckets || bucketsEnd <= buckets || !nodes || nodesEnd <= nodes) return nullptr;

        const auto bucketCount = static_cast<std::size_t>(bucketsEnd - buckets);
        if (bucketCount & (bucketCount - 1)) return nullptr;
        const auto nodeCount = static_cast<std::size_t>(nodesEnd - nodes);
        auto index = buckets[(bucketCount - 1) & id];
        for (auto remaining = nodeCount; remaining && index < nodeCount; --remaining) {
            const auto& node = nodes[index];
            if (node.id == id) return node.storage;
            index = node.next;
        }
        return nullptr;
    }

    template <class Element>
    static Element* page(const void* storage, std::size_t beginOffset, std::size_t endOffset, std::size_t index) {
        const auto* begin = field<Element* const*>(storage, beginOffset);
        const auto* end = field<Element* const*>(storage, endOffset);
        return begin && end > begin && index < static_cast<std::size_t>(end - begin) ? begin[index] : nullptr;
    }

    void* context;
};

}
