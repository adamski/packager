#include "app.h"




//
//PackagerExample::App implementation

namespace PackagerExample { namespace {	//begin internal namespace

using namespace Reflex;

class AppImpl : public App
{
public:
	
	static constexpr UInt16 kChunkVersion = 0;

	AppImpl()
		: App(MakeKey32("PackagerExample"), kChunkVersion)
	{
		output.Log("PackagerExample constructed");
	}



	//put your interface implementation here, eg

	//void SetSomething(SomeType something) override
	//{
	//	m_something = something;
	//
	//	Notify(true);	//publish state change
	//}

	//SomeType GetSomething() const override
	//{
	//	return m_something;
	//}



	//Data::iSerializable callbacks

	void OnReset(Key32 context) override
	{
	}

	void OnRestore(Data::Archive::View & stream, Key32 context) override
	{
	}

	bool OnImport(UInt16 version, Data::Archive::View & stream, Key32 context) override
	{
		return false;
	}

	void OnStore(Data::Archive & stream) const override
	{
		//if you change/add stored data here, you will need to increment kChunkVersion, as previous chunks will be invalid
		//after changing the kChunkVersion, previous version chunks will be restored by the OnImport callback
	}

};

} }	//end internal namespace

Reflex::Unretained <PackagerExample::App> PackagerExample::App::Create()
{
	return New<PackagerExample::AppImpl>();
}

Reflex::Output PackagerExample::output("PackagerExample");
