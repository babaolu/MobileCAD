#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <vector>

namespace rendering
{

struct Vertex
{
    float position[3]{0.0f, 0.0f, 0.0f};
    float normal[3]{0.0f, 1.0f, 0.0f};
    float color[3]{0.8f, 0.8f, 0.8f};
    float pbr[3]{0.35f, 0.35f, 0.0f};  // x: metallic, y: roughness, z: surfaceId

    static VkVertexInputBindingDescription getBindingDescription();
    static std::array<VkVertexInputAttributeDescription, 4> getAttributeDescriptions();
};

// Vertex/index buffers of one mesh. Destroying or replacing a MeshBuffer never frees its Vulkan
// handles directly, since a submitted frame may still draw them: they go to a retire queue tagged
// with the last submitted frame and are freed once that frame has completed. Render thread only.
class MeshBuffer
{
   public:
    MeshBuffer(VkDevice device, VkPhysicalDevice physicalDevice,
               const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices = {});
    ~MeshBuffer();

    // Non-copyable
    MeshBuffer(const MeshBuffer&) = delete;
    MeshBuffer& operator=(const MeshBuffer&) = delete;

    // Movable
    MeshBuffer(MeshBuffer&& other) noexcept;
    MeshBuffer& operator=(MeshBuffer&& other) noexcept;

    VkBuffer getVertexBuffer() const noexcept { return m_vertexBuffer; }
    VkBuffer getIndexBuffer() const noexcept { return m_indexBuffer; }
    uint32_t getVertexCount() const noexcept { return m_vertexCount; }
    uint32_t getIndexCount() const noexcept { return m_indexCount; }
    bool hasIndices() const noexcept { return m_indexBuffer != VK_NULL_HANDLE && m_indexCount > 0; }

    static uint32_t findMemoryType(VkPhysicalDevice physDevice, uint32_t typeFilter,
                                   VkMemoryPropertyFlags properties);

    static void setSubmittedSerial(uint64_t serial) { s_submittedSerial = serial; }
    static void freeRetired(uint64_t completedSerial);  // entries whose frame has completed
    static void flushRetired();                         // everything; the device must be idle
    static void abandonRetired();  // device lost: forget the handles without Vulkan calls

   private:
    struct Retired
    {
        VkDevice device{VK_NULL_HANDLE};
        VkBuffer vertexBuffer{VK_NULL_HANDLE};
        VkDeviceMemory vertexMemory{VK_NULL_HANDLE};
        VkBuffer indexBuffer{VK_NULL_HANDLE};
        VkDeviceMemory indexMemory{VK_NULL_HANDLE};
        uint64_t serial{0};
    };
    static std::vector<Retired> s_retired;  // serials ascend
    static uint64_t s_submittedSerial;

    VkDevice m_device{VK_NULL_HANDLE};
    VkBuffer m_vertexBuffer{VK_NULL_HANDLE};
    VkDeviceMemory m_vertexMemory{VK_NULL_HANDLE};
    uint32_t m_vertexCount{0};

    VkBuffer m_indexBuffer{VK_NULL_HANDLE};
    VkDeviceMemory m_indexMemory{VK_NULL_HANDLE};
    uint32_t m_indexCount{0};

    void cleanup() noexcept;  // retires the handles
    void createBuffer(VkDevice device, VkPhysicalDevice physicalDevice, VkDeviceSize size,
                      VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, VkBuffer& buffer,
                      VkDeviceMemory& bufferMemory);
};

}  // namespace rendering
