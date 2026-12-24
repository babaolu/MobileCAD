#include "rendering/MeshBuffer.h"

#include <cstring>
#include <stdexcept>

namespace rendering
{

std::vector<MeshBuffer::Retired> MeshBuffer::s_retired;
uint64_t MeshBuffer::s_submittedSerial = 0;

VkVertexInputBindingDescription Vertex::getBindingDescription()
{
    VkVertexInputBindingDescription bindingDescription{};
    bindingDescription.binding = 0;
    bindingDescription.stride = sizeof(Vertex);
    bindingDescription.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    return bindingDescription;
}

std::array<VkVertexInputAttributeDescription, 4> Vertex::getAttributeDescriptions()
{
    std::array<VkVertexInputAttributeDescription, 4> attributeDescriptions{};

    // Location 0: position
    attributeDescriptions[0].binding = 0;
    attributeDescriptions[0].location = 0;
    attributeDescriptions[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    attributeDescriptions[0].offset = offsetof(Vertex, position);

    // Location 1: normal
    attributeDescriptions[1].binding = 0;
    attributeDescriptions[1].location = 1;
    attributeDescriptions[1].format = VK_FORMAT_R32G32B32_SFLOAT;
    attributeDescriptions[1].offset = offsetof(Vertex, normal);

    // Location 2: color
    attributeDescriptions[2].binding = 0;
    attributeDescriptions[2].location = 2;
    attributeDescriptions[2].format = VK_FORMAT_R32G32B32_SFLOAT;
    attributeDescriptions[2].offset = offsetof(Vertex, color);

    // Location 3: pbr (metallic, roughness, surfaceId)
    attributeDescriptions[3].binding = 0;
    attributeDescriptions[3].location = 3;
    attributeDescriptions[3].format = VK_FORMAT_R32G32B32_SFLOAT;
    attributeDescriptions[3].offset = offsetof(Vertex, pbr);

    return attributeDescriptions;
}

uint32_t MeshBuffer::findMemoryType(VkPhysicalDevice physDevice, uint32_t typeFilter,
                                    VkMemoryPropertyFlags properties)
{
    VkPhysicalDeviceMemoryProperties memProperties;
    vkGetPhysicalDeviceMemoryProperties(physDevice, &memProperties);

    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++)
    {
        if ((typeFilter & (1 << i)) &&
            (memProperties.memoryTypes[i].propertyFlags & properties) == properties)
        {
            return i;
        }
    }
    throw std::runtime_error("Failed to find suitable memory type for buffer");
}

void MeshBuffer::createBuffer(VkDevice device, VkPhysicalDevice physicalDevice, VkDeviceSize size,
                              VkBufferUsageFlags usage, VkMemoryPropertyFlags properties,
                              VkBuffer& buffer, VkDeviceMemory& bufferMemory)
{
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateBuffer(device, &bufferInfo, nullptr, &buffer) != VK_SUCCESS)
    {
        throw std::runtime_error("Failed to create buffer");
    }

    VkMemoryRequirements memRequirements;
    vkGetBufferMemoryRequirements(device, buffer, &memRequirements);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    allocInfo.memoryTypeIndex =
        findMemoryType(physicalDevice, memRequirements.memoryTypeBits, properties);

    if (vkAllocateMemory(device, &allocInfo, nullptr, &bufferMemory) != VK_SUCCESS)
    {
        vkDestroyBuffer(device, buffer, nullptr);
        buffer = VK_NULL_HANDLE;
        throw std::runtime_error("Failed to allocate buffer memory");
    }

    if (vkBindBufferMemory(device, buffer, bufferMemory, 0) != VK_SUCCESS)
    {
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, bufferMemory, nullptr);
        buffer = VK_NULL_HANDLE;
        bufferMemory = VK_NULL_HANDLE;
        throw std::runtime_error("Failed to bind buffer memory");
    }
}

MeshBuffer::MeshBuffer(VkDevice device, VkPhysicalDevice physicalDevice,
                       const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices)
    : m_device(device),
      m_vertexCount(static_cast<uint32_t>(vertices.size())),
      m_indexCount(static_cast<uint32_t>(indices.size()))
{
    if (m_vertexCount == 0)
    {
        return;
    }

    VkMemoryPropertyFlags memProperties =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

    // 1. Create and upload vertex buffer
    VkDeviceSize vertexBufferSize = sizeof(Vertex) * vertices.size();
    createBuffer(device, physicalDevice, vertexBufferSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                 memProperties, m_vertexBuffer, m_vertexMemory);

    void* data = nullptr;
    if (vkMapMemory(device, m_vertexMemory, 0, vertexBufferSize, 0, &data) != VK_SUCCESS)
    {
        cleanup();
        throw std::runtime_error("Failed to map vertex buffer memory");
    }
    std::memcpy(data, vertices.data(), static_cast<size_t>(vertexBufferSize));
    vkUnmapMemory(device, m_vertexMemory);

    // 2. Create and upload index buffer (if indices provided)
    if (m_indexCount > 0)
    {
        VkDeviceSize indexBufferSize = sizeof(uint32_t) * indices.size();
        createBuffer(device, physicalDevice, indexBufferSize, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                     memProperties, m_indexBuffer, m_indexMemory);

        void* indexData = nullptr;
        if (vkMapMemory(device, m_indexMemory, 0, indexBufferSize, 0, &indexData) != VK_SUCCESS)
        {
            cleanup();
            throw std::runtime_error("Failed to map index buffer memory");
        }
        std::memcpy(indexData, indices.data(), static_cast<size_t>(indexBufferSize));
        vkUnmapMemory(device, m_indexMemory);
    }
}

MeshBuffer::~MeshBuffer()
{
    cleanup();
}

MeshBuffer::MeshBuffer(MeshBuffer&& other) noexcept
    : m_device(other.m_device),
      m_vertexBuffer(other.m_vertexBuffer),
      m_vertexMemory(other.m_vertexMemory),
      m_vertexCount(other.m_vertexCount),
      m_indexBuffer(other.m_indexBuffer),
      m_indexMemory(other.m_indexMemory),
      m_indexCount(other.m_indexCount)
{
    other.m_device = VK_NULL_HANDLE;
    other.m_vertexBuffer = VK_NULL_HANDLE;
    other.m_vertexMemory = VK_NULL_HANDLE;
    other.m_vertexCount = 0;
    other.m_indexBuffer = VK_NULL_HANDLE;
    other.m_indexMemory = VK_NULL_HANDLE;
    other.m_indexCount = 0;
}

MeshBuffer& MeshBuffer::operator=(MeshBuffer&& other) noexcept
{
    if (this != &other)
    {
        cleanup();
        m_device = other.m_device;
        m_vertexBuffer = other.m_vertexBuffer;
        m_vertexMemory = other.m_vertexMemory;
        m_vertexCount = other.m_vertexCount;
        m_indexBuffer = other.m_indexBuffer;
        m_indexMemory = other.m_indexMemory;
        m_indexCount = other.m_indexCount;

        other.m_device = VK_NULL_HANDLE;
        other.m_vertexBuffer = VK_NULL_HANDLE;
        other.m_vertexMemory = VK_NULL_HANDLE;
        other.m_vertexCount = 0;
        other.m_indexBuffer = VK_NULL_HANDLE;
        other.m_indexMemory = VK_NULL_HANDLE;
        other.m_indexCount = 0;
    }
    return *this;
}

void MeshBuffer::cleanup() noexcept
{
    if (m_device != VK_NULL_HANDLE &&
        (m_vertexBuffer != VK_NULL_HANDLE || m_indexBuffer != VK_NULL_HANDLE))
    {
        s_retired.push_back({m_device, m_vertexBuffer, m_vertexMemory, m_indexBuffer, m_indexMemory,
                             s_submittedSerial});
    }
    m_device = VK_NULL_HANDLE;
    m_vertexBuffer = VK_NULL_HANDLE;
    m_vertexMemory = VK_NULL_HANDLE;
    m_indexBuffer = VK_NULL_HANDLE;
    m_indexMemory = VK_NULL_HANDLE;
    m_vertexCount = 0;
    m_indexCount = 0;
}

void MeshBuffer::freeRetired(uint64_t completedSerial)
{
    size_t n = 0;
    while (n < s_retired.size() && s_retired[n].serial <= completedSerial)
    {
        // Destroying VK_NULL_HANDLE is a no-op (meshes without indices)
        const Retired& r = s_retired[n++];
        vkDestroyBuffer(r.device, r.indexBuffer, nullptr);
        vkFreeMemory(r.device, r.indexMemory, nullptr);
        vkDestroyBuffer(r.device, r.vertexBuffer, nullptr);
        vkFreeMemory(r.device, r.vertexMemory, nullptr);
    }
    s_retired.erase(s_retired.begin(), s_retired.begin() + static_cast<std::ptrdiff_t>(n));
}

void MeshBuffer::flushRetired()
{
    freeRetired(UINT64_MAX);
    s_submittedSerial = 0;  // the next device counts its frames from the start
}

void MeshBuffer::abandonRetired()
{
    s_retired.clear();
    s_submittedSerial = 0;
}

}  // namespace rendering
